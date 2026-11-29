#include "expressions.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <stdatomic.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct { const char *id; const char *folder; bool loop; } clip_t;
static const clip_t clips[FACE_COUNT] = {
    [FACE_IDLE]={"core_idle_01","core",true}, [FACE_WAKE]={"core_wake_01","core",false},
    [FACE_LISTEN]={"core_listen_01","core",true}, [FACE_THINK]={"core_think_01","core",true},
    [FACE_SPEAK]={"core_speak_01","core",true}, [FACE_BUSY]={"core_busy_01","core",true},
    [FACE_SUCCESS]={"core_success_01","core",false}, [FACE_ERROR]={"core_error_01","core",false},
    [FACE_BORED]={"mood_bored_01","mood",true}, [FACE_SLEEP]={"mood_sleep_01","mood",true},
    [FACE_HAPPY]={"mood_happy_01","mood",false}, [FACE_SORRY]={"mood_sorry_01","mood",false},
    [FACE_NOTIFY]={"proactive_notify_01","proactive",false},
    [FACE_CONFIRM]={"proactive_confirm_01","proactive",true},
    [FACE_FOLLOWUP]={"proactive_followup_01","proactive",true},
    [FACE_BLINK]={"transition_blink_01","transition",false},
    [FACE_BIRTHDAY]={"egg_birthday_01","eggs",false}, [FACE_NEWYEAR]={"egg_newyear_01","eggs",false},
    [FACE_PRAISE]={"egg_praise_01","eggs",false}, [FACE_LONGTIME]={"egg_longtime_01","eggs",false},
};
static atomic_int looping=FACE_IDLE;
static atomic_bool reset_clip;
static QueueHandle_t events;
static bool ready, unavailable[FACE_COUNT];
static FILE *stream;
static face_t playing, previous_loop;
static unsigned frame, frames;
static int64_t blink_end;
void player_wake_display(void);

bool face_loops(face_t face) { return face>FACE_NONE && face<FACE_COUNT && clips[face].loop; }

bool face_reserved_file(const char *name) {
    for (face_t i=FACE_IDLE;i<FACE_COUNT;++i) {
        size_t n=strlen(clips[i].id);
        if(!strncasecmp(name,clips[i].id,n) && !strcasecmp(name+n,".anm")) return true;
    }
    return false;
}

face_t face_reply(const char *id) {
    if (!strcmp(id,clips[FACE_ERROR].id)) return FACE_ERROR;
    for (face_t i=FACE_BORED;i<FACE_COUNT;++i)
        if (i!=FACE_BLINK && !strcmp(id,clips[i].id)) return i;
    return FACE_NONE;
}

void face_init(void) { events=xQueueCreate(8,sizeof(face_t)); }

void face_set(face_t state) {
    if (face_loops(state) && atomic_exchange(&looping,state)!=(int)state) player_wake_display();
}

void face_once(face_t event) {
    if (events && event>FACE_NONE && event<FACE_COUNT && !face_loops(event)) {
        if (xQueueSend(events,&event,0)==pdTRUE) player_wake_display();
    }
}

void face_reset(void) {
    if(events) xQueueReset(events);
    atomic_store(&looping,FACE_IDLE);
    atomic_store(&reset_clip,true);
    player_wake_display();
}

static void close_clip(void) {
    if(stream) fclose(stream);
    stream=NULL;
    playing=FACE_NONE;
}

void face_media(bool mounted) {
    close_clip();
    previous_loop=FACE_NONE;
    ready=mounted;
    memset(unavailable,0,sizeof unavailable);
}

static bool start_clip(face_t face) {
    if(face==FACE_NONE||unavailable[face]) return false;
    char path[96];
    snprintf(path,sizeof path,"/sd/expressions/%s/%s.anm",clips[face].folder,clips[face].id);
    FILE *file=fopen(path,"rb");
    if(!file && face<FACE_BIRTHDAY) {
        snprintf(path,sizeof path,"/sd/expressions/%s.anm",clips[face].id);
        file=fopen(path,"rb");
    }
    uint32_t data[4];
    struct stat st;
    if(!file||fread(data,1,sizeof data,file)!=sizeof data||data[0]!=0x314d4e41||
       data[1]!=240||data[2]!=240||!data[3]||fstat(fileno(file),&st)||
       (uint64_t)st.st_size!=16ULL+57604ULL*data[3]) {
        if(file) fclose(file);
        unavailable[face]=true;
        return false;
    }
    close_clip();
    stream=file;
    playing=face;
    frame=0;
    frames=data[3];
    blink_end=face==FACE_BLINK?esp_timer_get_time()+300000:0;
    return true;
}

void face_read_error(void) {
    if(playing!=FACE_NONE) {
        ESP_LOGW("face","SD read failed for %s",clips[playing].id);
        unavailable[playing]=true;
    }
    close_clip();
}

FILE *face_frame(bool camera,uint32_t *duration) {
    if(atomic_exchange(&reset_clip,false)) {close_clip();previous_loop=FACE_NONE;}
    if(!ready) {
        if(events) xQueueReset(events);
        return NULL;
    }
    face_t wanted=atomic_load(&looping);
    if(camera && wanted==FACE_IDLE) wanted=FACE_NONE;
    if(stream && ((blink_end&&esp_timer_get_time()>=blink_end)||
       (!face_loops(playing)&&frame>=frames))) close_clip();

    if(!stream||face_loops(playing)) {
        face_t event;
        while(events && xQueueReceive(events,&event,0)==pdTRUE) {
            if(start_clip(event)) break;
        }
    }
    if(!stream||face_loops(playing)) {
        if(playing!=wanted) close_clip();
        if(!stream) {
            bool transition=previous_loop!=FACE_NONE && wanted!=FACE_NONE && previous_loop!=wanted;
            previous_loop=wanted;
            if(!(transition && start_clip(FACE_BLINK)) && !start_clip(wanted)) return NULL;
        } else if(frame>=frames) {
            if(fseek(stream,16,SEEK_SET)) {face_read_error();return NULL;}
            frame=0;
        }
    }

    if(fread(duration,1,sizeof *duration,stream)!=sizeof *duration) {face_read_error();return NULL;}
    if(playing==FACE_BLINK) {
        uint32_t left= (uint32_t)((blink_end-esp_timer_get_time()+999)/1000);
        if(left>300) left=10;
        if(*duration>left) *duration=left;
    }
    ++frame;
    return stream;
}
