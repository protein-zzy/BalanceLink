using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace BalanceLink {
    internal static class SelfTest {
        private static void Verify(bool yes,string test) { if(!yes) throw new InvalidOperationException(test); }
        private static int FreePort() {
            var socket=new TcpListener(IPAddress.Loopback,0); socket.Start();
            int port=((IPEndPoint)socket.LocalEndpoint).Port; socket.Stop(); return port;
        }

        internal static int Run(string report) {
            try {
                using(var output=new StreamWriter(report)) {
                    var app=new Application();
                    Window view;
                    using(var xaml=Assembly.GetExecutingAssembly().GetManifestResourceStream("MainWindow.xaml"))
                        view=(Window)XamlReader.Load(xaml);
                    new Dashboard(view).Connect();
                    Verify(view.FindName("Start")!=null && view.FindName("ProfileName")!=null,"WPF controls");
                    ((System.Windows.Controls.Button)view.FindName("AppearanceNav")).RaiseEvent(
                        new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
                    Verify(((FrameworkElement)view.FindName("AppearancePage")).Visibility==Visibility.Visible,"Appearance navigation");
                    ((System.Windows.Controls.ComboBox)view.FindName("ThemeChoice")).SelectedIndex=1;
                    Verify(((SolidColorBrush)view.Resources["Theme.Canvas"]).Color==ThemePack.ParseColor("#111D2C"),"Live dark preview");
                    ((System.Windows.Controls.TextBox)view.FindName("ThemeAccent")).Text="#B867E6";
                    Verify(((SolidColorBrush)view.Resources["Theme.Accent"]).Color==ThemePack.ParseColor("#B867E6"),"Live custom color");
                    view.Measure(new Size(1130,800)); view.Arrange(new Rect(0,0,1130,800)); view.UpdateLayout();
                    output.WriteLine("PASS WPF XAML, appearance navigation, built-in and custom live theme");
                    CheckThemeRoundTrip(Path.GetDirectoryName(Path.GetFullPath(report)));
                    output.WriteLine("PASS editable theme ZIP round trip, background PNG, music WAV, malformed path rejection");
                    if(Environment.GetEnvironmentVariable("CARLINK_TEST_MEDIA")=="1") {
                        CheckMediaDecoder();
                        output.WriteLine("PASS Windows media decoder opens example WAV");
                    }
                    view.Close(); app.Shutdown();

                    var p=ModelProfile.Create(true);
                    var settings=new Settings { Bind="127.0.0.1", Port=FreePort(),DeviceToken=Settings.NewToken(),
                        Profiles=new List<ModelProfile>{p,ModelProfile.Create(false)} };
                    Verify(settings.Snapshot().Profiles.Count==2,"Profiles round trip");
                    using(var gateway=new Gateway(settings,true,_=>{})) {
                        var root="http://127.0.0.1:"+gateway.Port;
                        var payload=new byte[]{2,0,0,0,4,0,0,0,255,216,1,0,2,0};
                        string plan,expression;
                        byte[] wave=Fetch(root+"/v1/assist",payload,settings.DeviceToken,out plan,out expression);
                        Verify(wave.Length==48000&&plan==null&&expression=="mood_happy_01","PCM and expression response in safe mode");
                        try { Fetch(root+"/v1/assist",payload,"wrong",out plan,out expression); throw new InvalidOperationException("expected 401"); }
                        catch(WebException e){
                            if(e.Response==null) throw;
                            using(var response=(HttpWebResponse)e.Response) Verify((int)response.StatusCode==401,"authentication");
                        }
                    }
                    output.WriteLine("PASS ESP32 authenticated binary upload, PCM, expression and no action in local mode");

                    using(var stub=new ProviderStub())
                    using(var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(10))) {
                        p.ChatUrl=stub.Url+"/chat/completions";
                        var answer=Providers.Ask(p,new byte[320],new byte[]{255,216},true,timeout.Token);
                        Verify(answer.Plan=="F:120"&&answer.Text=="收到"&&answer.Expression=="egg_praise_01","Ark mode, actions and expression");
                        Verify(Providers.ValidateExpression("core_speak_01")==""&&Providers.ValidateExpression("../escape")=="","expression allowlist");
                        p.Kind="compatible";p.AsrUrl=stub.Url+"/audio/transcriptions";
                        answer=Providers.Ask(p,new byte[320],new byte[]{255,216},false,timeout.Token);
                        Verify(answer.Plan==""&&answer.Text=="收到","Compatible mode no-action gate");
                        Verify(stub.AudioAndImage && stub.Multipart && stub.TextAndImage,"Provider request modalities");
                    }
                    output.WriteLine("PASS Ark audio+image, compatible transcription+vision, action and expression allowlists");
                }
                return 0;
            } catch(Exception e) { File.AppendAllText(report,"FAIL "+e+Environment.NewLine); return 1; }
        }

        private static void CheckMediaDecoder() {
            string file=Path.Combine(Path.GetTempPath(),"carlink-media-"+Guid.NewGuid().ToString("N")+".wav");
            var player=new MediaPlayer();
            var frame=new System.Windows.Threading.DispatcherFrame();
            var timer=new System.Windows.Threading.DispatcherTimer{Interval=TimeSpan.FromSeconds(8)};
            bool opened=false;
            timer.Tick+=(w,e)=>{frame.Continue=false;};
            player.MediaOpened+=(w,e)=>{opened=player.NaturalDuration.HasTimeSpan&&player.NaturalDuration.TimeSpan.TotalSeconds>=7;frame.Continue=false;};
            player.MediaFailed+=(w,e)=>{frame.Continue=false;};
            try {
                File.WriteAllBytes(file,ThemeExamples.Create().Music);
                player.Volume=0;
                timer.Start();
                player.Open(new Uri(file));
                System.Windows.Threading.Dispatcher.PushFrame(frame);
                Verify(opened,"Windows WAV decoder");
            } finally {timer.Stop();player.Close();File.Delete(file);}
        }

        private static void CheckThemeRoundTrip(string folder) {
            string file=Path.Combine(folder,"theme-test-"+Guid.NewGuid().ToString("N")+".cltheme");
            try {
                var pack=ThemeExamples.Create();
                pack.Manifest.Name="编辑验证";
                pack.Manifest.Accent="#985528";
                pack.Save(file);
                var imported=ThemePack.Load(file);
                Verify(imported.Manifest.Name=="编辑验证"&&imported.Manifest.Accent=="#985528","custom theme values");
                Verify(imported.GetBackground().PixelWidth==960 && imported.Music.Length>44,"theme assets");
                imported.Manifest.Name="再次编辑";
                imported.Save(file);
                Verify(ThemePack.Load(file).Manifest.Name=="再次编辑","editing an imported theme");
                using(var stream=File.Open(file,FileMode.Open))
                using(var zip=new ZipArchive(stream,ZipArchiveMode.Update))
                    zip.CreateEntry("../carlink.local.json");
                try { ThemePack.Load(file); throw new InvalidOperationException("invalid paths accepted"); }
                catch(InvalidDataException) { }
            } finally {if(File.Exists(file)) File.Delete(file);}
        }

        private static byte[] Fetch(string url,byte[] payload,string token,out string plan,out string expression) {
            var request=(HttpWebRequest)WebRequest.Create(url);
            request.Proxy=null; request.Method="POST"; request.ContentType="application/x-car-media"; request.KeepAlive=false;
            request.ServicePoint.Expect100Continue=false;
            request.Headers["X-Car-Token"]=token;
            request.ContentLength=payload.Length;
            using(var stream=request.GetRequestStream()) stream.Write(payload,0,payload.Length);
            using(var reply=(HttpWebResponse)request.GetResponse())
            using(var stream=reply.GetResponseStream())
            using(var bytes=new MemoryStream()) {
                plan=reply.Headers["X-Car-Plan"];
                expression=reply.Headers["X-Car-Expression"];
                stream.CopyTo(bytes);
                return bytes.ToArray();
            }
        }

        private sealed class ProviderStub : IDisposable {
            private readonly TcpListener listener=new TcpListener(IPAddress.Loopback,0);
            internal volatile bool AudioAndImage,Multipart,TextAndImage;
            internal string Url { get { return "http://127.0.0.1:"+((IPEndPoint)listener.LocalEndpoint).Port; } }

            internal ProviderStub() {
                listener.Start();
                new Thread(Run) { IsBackground=true }.Start();
            }

            private void Run() {
                for(int i=0;i<3;i++){
                    try {
                        using(var c=listener.AcceptTcpClient())
                        using(var s=c.GetStream()) {
                            c.ReceiveTimeout=6000;
                            var header=new StringBuilder();
                            while(header.Length<8192) {
                                int b=s.ReadByte(); if(b<0) return;
                                header.Append((char)b);
                                if(header.Length>=4&&header.ToString(header.Length-4,4)=="\r\n\r\n") break;
                            }
                            var raw=header.ToString();
                            var m=System.Text.RegularExpressions.Regex.Match(raw,@"(?im)^Content-Length:\s*(\d+)");
                            int length=m.Success?Int32.Parse(m.Groups[1].Value):0;
                            if(raw.IndexOf("Expect: 100-continue",StringComparison.OrdinalIgnoreCase)>=0) {
                                byte[] cont=Encoding.ASCII.GetBytes("HTTP/1.1 100 Continue\r\n\r\n");
                                s.Write(cont,0,cont.Length);
                            }
                            var data=new byte[length]; int offset=0;
                            while(offset<length) {int b=s.Read(data,offset,length-offset);if(b==0)return;offset+=b;}
                            var body=Encoding.UTF8.GetString(data);
                            bool speech=raw.StartsWith("POST /audio/transcriptions ");
                            bool photo=body.Contains("image_url")&&body.Contains("data:image/jpeg;base64,");
                            if(speech) Multipart=raw.Contains("multipart/form-data")&&body.Contains("RIFF")&&body.Contains("recording.wav");
                            else {
                                AudioAndImage|=photo&&body.Contains("input_audio");
                                TextAndImage|=photo&&body.Contains("向前");
                            }
                            string answer=speech?Settings.Json.Serialize(new{text="向前"}):
                               Settings.Json.Serialize(new {choices=new[]{new{message=new{content=Settings.Json.Serialize(
                                   new{transcript="向前",reply="收到",expression="egg_praise_01",steps=new[]{new{action="forward",duration_ms=120}}})}}}});
                            byte[] bytes=Encoding.UTF8.GetBytes(answer);
                            byte[] h=Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "+bytes.Length+"\r\n\r\n");
                            s.Write(h,0,h.Length);s.Write(bytes,0,bytes.Length);
                        }
                    } catch(SocketException){return;}
                    catch(IOException){return;}
                    catch(ObjectDisposedException){return;}
                }
            }
            public void Dispose(){listener.Stop();}
        }
    }
}
