using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;

namespace BalanceLink {
    internal sealed class Gateway : IDisposable {
        private const int ImageMax=128*1024, AudioMax=640000;
        private readonly Settings config;
        private readonly bool testMode;
        private readonly Action<string> log;
        private readonly TcpListener listener;
        private readonly CancellationTokenSource stop=new CancellationTokenSource();
        private readonly SemaphoreSlim connections=new SemaphoreSlim(8), jobs=new SemaphoreSlim(1);
        private readonly HashSet<TcpClient> clients=new HashSet<TcpClient>();
        internal int Port { get { return ((IPEndPoint)listener.LocalEndpoint).Port; } }

        internal Gateway(Settings settings,bool test,Action<string> status) {
            config=settings.Snapshot();
            testMode=test;
            log=status;
            listener=new TcpListener(IPAddress.Parse(config.Bind),config.Port);
            listener.Start(8);
            new Thread(Accept) { IsBackground=true, Name="BalanceLink HTTP listener" }.Start();
        }

        private void Accept() {
            while(!stop.IsCancellationRequested) {
                TcpClient peer;
                try { peer=listener.AcceptTcpClient(); }
                catch(SocketException) { break; }
                catch(ObjectDisposedException) { break; }
                lock(clients) {
                    if(stop.IsCancellationRequested||!connections.Wait(0)) {peer.Close(); continue;}
                    clients.Add(peer);
                }
                ThreadPool.QueueUserWorkItem(_=>{
                    try { Process(peer); }
                    catch(Exception e) { if(!stop.IsCancellationRequested) log("连接处理失败 · "+SafeError(e)); }
                    finally { lock(clients) clients.Remove(peer); peer.Close(); connections.Release(); }
                });
            }
        }

        private sealed class Request {
            internal string Method,Path;
            internal Dictionary<string,string> Headers=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
            internal int HeaderBytes;
        }

        private static string Line(NetworkStream stream,Request request) {
            using(var bytes=new MemoryStream()) {
                while(request.HeaderBytes++<8192) {
                    int value=stream.ReadByte();
                    if(value<0) throw new SocketException();
                    if(value==10) return Encoding.ASCII.GetString(bytes.ToArray()).TrimEnd('\r');
                    if(value<32&&value!=9&&value!=13 || value>126) throw new InvalidDataException();
                    bytes.WriteByte((byte)value);
                }
                throw new InvalidDataException();
            }
        }

        private static Request ReadRequest(NetworkStream stream) {
            var r=new Request();
            var first=Line(stream,r).Split(' ');
            if(first.Length!=3 || (first[2]!="HTTP/1.1"&&first[2]!="HTTP/1.0")) throw new InvalidDataException();
            r.Method=first[0]; r.Path=first[1];
            string line;
            while((line=Line(stream,r)).Length>0) {
                int split=line.IndexOf(':');
                if(split<=0) throw new InvalidDataException();
                var name=line.Substring(0,split).Trim();
                if(r.Headers.ContainsKey(name)) throw new InvalidDataException();
                r.Headers.Add(name,line.Substring(split+1).Trim());
            }
            return r;
        }

        private static bool TokenMatches(string desired,string supplied) {
            if(supplied==null || desired.Length!=supplied.Length) return false;
            int diff=0;
            for(int i=0;i<desired.Length;i++) diff|=desired[i]^supplied[i];
            return diff==0;
        }

        private static void Send(NetworkStream stream,int code,string status,byte[] body,string content,string plan="",string expression="") {
            var header=Encoding.ASCII.GetBytes("HTTP/1.1 "+code+" "+status+"\r\nConnection: close\r\nContent-Type: "+content+
                "\r\nContent-Length: "+body.Length+"\r\n"+(String.IsNullOrEmpty(plan)?"":"X-Car-Plan: "+plan+"\r\n")+
                (String.IsNullOrEmpty(expression)?"":"X-Car-Expression: "+expression+"\r\n")+"\r\n");
            stream.Write(header,0,header.Length);
            if(body.Length>0) stream.Write(body,0,body.Length);
        }
        private static void State(NetworkStream stream,int code,string status) {
            Send(stream,code,status,Encoding.UTF8.GetBytes(status),"text/plain; charset=utf-8");
        }

        private static void Reject(TcpClient peer,NetworkStream stream,int code,string status) {
            State(stream,code,status);
            peer.Client.Shutdown(SocketShutdown.Send);
            peer.ReceiveTimeout=300;
            var timer=System.Diagnostics.Stopwatch.StartNew();
            var discard=new byte[8192];
            try {
                for(int total=0;total<8+ImageMax+AudioMax && timer.ElapsedMilliseconds<600;) {
                    int count=stream.Read(discard,0,discard.Length);
                    if(count==0) break;
                    total+=count;
                }
            } catch(IOException) { }
        }

        private void Process(TcpClient peer) {
            string who=peer.Client.RemoteEndPoint.ToString();
            try {
                peer.ReceiveTimeout=7000;
                peer.SendTimeout=7000;
                using(var stream=peer.GetStream()) {
                    try {
                        var r=ReadRequest(stream);
                        if(r.Method=="GET"&&r.Path=="/health") {
                            var health=Settings.Json.Serialize(new { service="carlink", mode=testMode?"local":"model" });
                            Send(stream,200,"OK",Encoding.UTF8.GetBytes(health),"application/json");
                            return;
                        }
                        if(r.Method!="POST" || r.Path!="/v1/assist"){Reject(peer,stream,404,"Not Found");return;}
                        string token;
                        if(!r.Headers.TryGetValue("X-Car-Token",out token)||!TokenMatches(config.DeviceToken,token)) {
                            Reject(peer,stream,401,"Unauthorized");return;
                        }
                        string kind, rawSize;
                        if(!r.Headers.TryGetValue("Content-Type",out kind)||!kind.Equals("application/x-car-media",StringComparison.OrdinalIgnoreCase)) {
                            Reject(peer,stream,415,"Unsupported Media Type");return;
                        }
                        int size;
                        if(r.Headers.ContainsKey("Transfer-Encoding") || !r.Headers.TryGetValue("Content-Length",out rawSize) ||
                           !Int32.TryParse(rawSize,out size) || size<10 || size>8+ImageMax+AudioMax) {
                            Reject(peer,stream,400,"Invalid Content Length");return;
                        }
                        if(!jobs.Wait(0)){Reject(peer,stream,503,"Busy");return;}
                        try {
                            var upload=new byte[size];
                            int offset=0;
                            while(offset<size) {
                                int n=stream.Read(upload,offset,size-offset);
                                if(n==0) throw new InvalidDataException();
                                offset+=n;
                            }
                            int j=BitConverter.ToInt32(upload,0), a=BitConverter.ToInt32(upload,4);
                            if(j<0||j>ImageMax||a<=0||a>AudioMax||(a&1)!=0 || j+a+8!=size ||
                                j>0&&(j<2||upload[8]!=0xff||upload[9]!=0xd8)) throw new InvalidDataException();
                            log(who+" · 录音 "+a/32000.0+" 秒 · 照片 "+j+" B");
                            if(testMode) {
                                Send(stream,200,"OK",Tone(),"application/x-pcm-s16le",expression:"mood_happy_01");
                                log("本机三声测试音已回传。");
                                return;
                            }
                            byte[] wave;
                            Reply reply;
                            try {
                                using(var deadline=CancellationTokenSource.CreateLinkedTokenSource(stop.Token)) {
                                    deadline.CancelAfter(TimeSpan.FromSeconds(35));
                                    reply=Providers.Ask(config.Active,upload.Skip(8+j).ToArray(),upload.Skip(8).Take(j).ToArray(),config.AllowActions,deadline.Token);
                                    wave=Providers.Speak(config.Active,reply.Text,deadline.Token);
                                }
                            } catch(Exception e) {
                                log("上游请求失败 · "+SafeError(e));
                                State(stream,502,"Provider Error");return;
                            }
                            Send(stream,200,"OK",wave,"application/x-pcm-s16le",reply.Plan,reply.Expression);
                            log("已响应 · "+wave.Length+" B"+(reply.Plan.Length>0?" · 动作 "+reply.Plan:"")+
                                (reply.Expression.Length>0?" · 表情 "+reply.Expression:""));
                        } finally { jobs.Release(); }
                    } catch(InvalidDataException) {Reject(peer,stream,400,"Invalid Media");}
                }
            } catch(IOException) { }
            catch(SocketException) { }
            catch(ObjectDisposedException) { }
        }

        internal static string SafeError(Exception error) {
            if(error is OperationCanceledException) return "请求超时或已停止";
            if(error is InvalidOperationException) return error.Message;
            return error.GetType().Name;
        }

        private static byte[] Tone() {
            var bytes=new byte[48000];
            for(int i=0;i<24000;i++) {
                short value=i%8000<5400?(short)(8500*Math.Sin(2*Math.PI*(550+110*(i/8000))*i/24000)): (short)0;
                bytes[2*i]=(byte)value; bytes[2*i+1]=(byte)(value>>8);
            }
            return bytes;
        }

        public void Dispose() {
            stop.Cancel();
            listener.Stop();
            lock(clients) foreach(var client in clients) client.Close();
        }
    }
}
