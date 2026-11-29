#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include "assistant.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "usb/uvc_host.h"
#include "esp32s3/rom/tjpgd.h"
static SemaphoreHandle_t image_lock;
static uint8_t *latest,*working;
static bool valid;
static volatile bool connected;
static volatile bool restart_needed;
static volatile bool wanted;
static atomic_bool snapshot_pending;
static uint8_t *snapshot_target;
static size_t snapshot_capacity, snapshot_size;
static volatile uint8_t camera_address;

bool camera_snapshot(uint8_t *jpeg, size_t capacity, size_t *size) {
 if(!image_lock || !camera_address) return false;
 xSemaphoreTake(image_lock, portMAX_DELAY);
 snapshot_target=jpeg;
 snapshot_capacity=capacity;
 snapshot_size=0;
 atomic_store(&snapshot_pending,true);
 xSemaphoreGive(image_lock);
 for (unsigned i=0; i<150 && atomic_load(&snapshot_pending); ++i)
  vTaskDelay(pdMS_TO_TICKS(20));
 xSemaphoreTake(image_lock,portMAX_DELAY);
 atomic_store(&snapshot_pending,false);
 snapshot_target=NULL;
 *size=snapshot_size;
 xSemaphoreGive(image_lock);
 return *size != 0;
}
static uint32_t sequence;
static void driver_event(const uvc_host_driver_event_data_t *event,void *ctx){
 if(event->type==UVC_HOST_DRIVER_EVENT_DEVICE_CONNECTED){camera_address=event->device_connected.dev_addr;ESP_LOGI("camera","UVC detected address=%u, %u frame modes",camera_address,(unsigned)event->device_connected.frame_info_num);}
}
typedef struct {const uint8_t *data;size_t size,pos;} jpeg_source_t;
static UINT jpeg_read(JDEC *jd,BYTE *buf,UINT n){jpeg_source_t *s=jd->device;if(n>s->size-s->pos)n=s->size-s->pos;if(buf)memcpy(buf,s->data+s->pos,n);s->pos+=n;return n;}
static uint16_t xmap[640],ymap[480];
static UINT jpeg_output(JDEC *jd,void *bitmap,JRECT *rect){
 const uint8_t *p=bitmap;unsigned bw=rect->right-rect->left+1;
 for(unsigned y=rect->top;y<=rect->bottom;y++){
  if(y>=480)continue;
  uint8_t *row=working+ymap[y]*240;
  const uint8_t *src=p+(y-rect->top)*bw*3;
  for(unsigned x=rect->left;x<=rect->right;x++,src+=3){
   if(x<640)row[xmap[x]]=(src[0]&0xe0)|((src[1]>>3)&0x1c)|(src[2]>>6);
  }
 }
 return 1;
}
// Keep callbacks short: the worker owns each queued frame until it returns it.
static QueueHandle_t frames;
static bool queue_frame(const uvc_host_frame_t *frame,void *ctx){if(!wanted && !atomic_load(&snapshot_pending))return true;return xQueueSend(frames,&frame,0)!=pdTRUE;}
static void event_cb(const uvc_host_stream_event_data_t *event,void *ctx){
 if(event->type==UVC_HOST_DEVICE_DISCONNECTED){connected=false;camera_address=0;ESP_LOGW("camera","Disconnected");}
 else if(event->type==UVC_HOST_TRANSFER_ERROR){restart_needed=true;ESP_LOGW("camera","USB transfer error %d; scheduling stream recovery",event->transfer_error.error);}
 else if(event->type==UVC_HOST_FRAME_BUFFER_OVERFLOW){ESP_LOGW("camera","JPEG exceeds frame buffer");}
}
static void return_queued(uvc_host_stream_hdl_t stream){uvc_host_frame_t *frame;while(xQueueReceive(frames,&frame,0)==pdTRUE)uvc_host_frame_return(stream,frame);}
void camera_mode(bool enabled){wanted=enabled;ESP_LOGI("camera","Display mode %s",enabled?"CAMERA":"ANIMATION");}
bool camera_copy(uint8_t *dest,uint32_t *last){
 if(!image_lock)return false;
 xSemaphoreTake(image_lock,portMAX_DELAY);bool fresh=valid&&sequence!=*last;if(fresh){memcpy(dest,latest,57600);*last=sequence;}xSemaphoreGive(image_lock);return fresh;
}
static void camera_task(void *arg){
 image_lock=xSemaphoreCreateMutex();frames=xQueueCreate(2,sizeof(uvc_host_frame_t*));
 latest=heap_caps_calloc(1,57600,MALLOC_CAP_SPIRAM);working=heap_caps_calloc(1,57600,MALLOC_CAP_SPIRAM);
 uint8_t *workspace=malloc(8192);if(!latest||!working||!workspace){ESP_LOGE("camera","Insufficient memory");vTaskDelete(NULL);return;}
 uvc_host_driver_config_t driver={.driver_task_stack_size=4096,.driver_task_priority=5,.xCoreID=tskNO_AFFINITY,.create_background_task=true,.event_cb=driver_event};
 esp_err_t err=uvc_host_install(&driver);if(err!=ESP_OK){ESP_LOGE("camera","Install %s",esp_err_to_name(err));vTaskDelete(NULL);return;}
 for(;;){
  uvc_host_stream_hdl_t stream=NULL;
  uvc_host_stream_config_t config={.event_cb=event_cb,.frame_cb=queue_frame,
    .usb={.vid=UVC_HOST_ANY_VID,.pid=UVC_HOST_ANY_PID,.uvc_stream_index=0},
    .vs_format={.h_res=320,.v_res=240,.fps=15,.format=UVC_VS_FORMAT_MJPEG},
    .advanced={.frame_size=128*1024,.number_of_frame_buffers=3,.number_of_urbs=3,.urb_size=4096,.frame_heap_caps=MALLOC_CAP_SPIRAM}};
  if(camera_address){
   uvc_host_frame_info_t list[32];size_t count=32;
   if(uvc_host_get_frame_list(camera_address,0,&list,&count)==ESP_OK){
    int best=-1;unsigned distance=~0u;
    for(unsigned i=0;i<count;i++) {
     ESP_LOGI("camera","Mode format=%d %ux%u",list[i].format,list[i].h_res,list[i].v_res);
     if(list[i].format!=UVC_VS_FORMAT_MJPEG || list[i].h_res>640 || !list[i].h_res || !list[i].v_res)continue;
     unsigned pixels=list[i].h_res*list[i].v_res,d=pixels>76800?pixels-76800:76800-pixels;
     if(d<distance){distance=d;best=i;}
    }
    if(best>=0){config.vs_format.h_res=list[best].h_res;config.vs_format.v_res=list[best].v_res;
     uint32_t interval=list[best].default_interval;
     if(!list[best].interval_type)interval=list[best].interval_max;
     else for(unsigned j=0;j<list[best].interval_type && j<CONFIG_UVC_INTERVAL_ARRAY_SIZE;j++)if(list[best].interval[j]>interval)interval=list[best].interval[j];
     if(interval)config.vs_format.fps=10000000.0f/interval;
    }
   }
  }
  err=uvc_host_stream_open(&config,pdMS_TO_TICKS(5000),&stream);
  if(err!=ESP_OK){ESP_LOGW("camera","No compatible MJPEG camera: %s; D-=19 D+=20",esp_err_to_name(err));vTaskDelay(pdMS_TO_TICKS(3000));continue;}
  connected=true;restart_needed=false;
  ESP_LOGI("camera","UVC opened %ux%u MJPEG %.1f FPS",config.vs_format.h_res,config.vs_format.v_res,config.vs_format.fps);
  bool running=false;
  unsigned count=0,received=0;int64_t report=esp_timer_get_time(),decode_total=0,last_frame=esp_timer_get_time();
  while(connected && !restart_needed){
   if(!wanted && !atomic_load(&snapshot_pending)){
    if(running){
     err=uvc_host_stream_stop(stream);
     return_queued(stream);running=false;
     xSemaphoreTake(image_lock,portMAX_DELAY);valid=false;xSemaphoreGive(image_lock);
     ESP_LOGI("camera","Stream stopped; frame queue cleared (%s)",esp_err_to_name(err));
     if(err!=ESP_OK)break;
    }
    vTaskDelay(pdMS_TO_TICKS(20));continue;
   }
   if(!running){
    return_queued(stream);
    xSemaphoreTake(image_lock,portMAX_DELAY);valid=false;xSemaphoreGive(image_lock);
    err=uvc_host_stream_start(stream);
    if(err!=ESP_OK){ESP_LOGW("camera","Stream start failed: %s",esp_err_to_name(err));break;}
    running=true;last_frame=esp_timer_get_time();report=last_frame;received=0;decode_total=0;
    ESP_LOGI("camera","Stream started / resumed");
   }
   uvc_host_frame_t *frame;
   if(xQueueReceive(frames,&frame,pdMS_TO_TICKS(200))!=pdTRUE){
    if(esp_timer_get_time()-last_frame>4000000){ESP_LOGW("camera","No frames for 4 seconds; reopening stream");break;}
    continue;
   }
   last_frame=esp_timer_get_time();
   received++;
   if(atomic_load(&snapshot_pending)){
    xSemaphoreTake(image_lock,portMAX_DELAY);
    if(snapshot_target && frame->data_len && frame->data_len<=snapshot_capacity){
     memcpy(snapshot_target,frame->data,frame->data_len);
     snapshot_size=frame->data_len;
     atomic_store(&snapshot_pending,false);
    }
    xSemaphoreGive(image_lock);
   }
   int64_t decode_start=esp_timer_get_time();
   if(wanted){jpeg_source_t src={.data=frame->data,.size=frame->data_len};JDEC jd;
    JRESULT result=jd_prepare(&jd,jpeg_read,workspace,8192,&src);
    if(result==JDR_OK){
     if(count%60==0)ESP_LOGI("camera","JPEG actual %ux%u, %u bytes",jd.width,jd.height,(unsigned)frame->data_len);
     unsigned scale=jd.width>=960?2:((jd.width>=480 && jd.height>=320)?1:0);
     unsigned width=jd.width>>scale,height=jd.height>>scale;
     unsigned dw=240,dh=height*240/width;if(dh>240){dh=240;dw=width*240/height;}
     if(width>640 || height>480)result=JDR_FMT3;
     else {for(unsigned x=0;x<width;x++)xmap[x]=x*dw/width+(240-dw)/2;for(unsigned y=0;y<height;y++)ymap[y]=y*dh/height+(240-dh)/2;
      memset(working,0,57600);result=jd_decomp(&jd,jpeg_output,scale);}
    }
    if(result==JDR_OK){xSemaphoreTake(image_lock,portMAX_DELAY);uint8_t *previous=latest;latest=working;working=previous;valid=true;sequence++;xSemaphoreGive(image_lock);if(++count%60==0)ESP_LOGI("camera","Decoded %u live frames",count);}
    else if(++count%30==0)ESP_LOGW("camera","JPEG error %d",result);
   }
   decode_total+=esp_timer_get_time()-decode_start;
   if(esp_timer_get_time()-report>5000000){ESP_LOGI("camera","PERF received=%.1f FPS, processing=%.1f ms/frame, decoded=%u",received*1000000.0/(esp_timer_get_time()-report),received?decode_total/1000.0/received:0,count);report=esp_timer_get_time();received=0;decode_total=0;}
   uvc_host_frame_return(stream,frame);
   vTaskDelay(pdMS_TO_TICKS(5));
  }
  if(running && connected)uvc_host_stream_stop(stream);
  return_queued(stream);
  esp_err_t close_err=uvc_host_stream_close(stream);
  ESP_LOGI("camera","Stream closed for recovery: %s",esp_err_to_name(close_err));
  xSemaphoreTake(image_lock,portMAX_DELAY);valid=false;xSemaphoreGive(image_lock);
  vTaskDelay(pdMS_TO_TICKS(300));
 }
}
void camera_start(void){xTaskCreatePinnedToCore(camera_task,"uvc_camera",8192,NULL,3,NULL,1);}



