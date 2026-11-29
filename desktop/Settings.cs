using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Web.Script.Serialization;

namespace BalanceLink {
    public sealed class ModelProfile {
        public string Name { get; set; }
        public string Kind { get; set; }
        public string ChatUrl { get; set; }
        public string Model { get; set; }
        public string ModelKey { get; set; }
        public bool Vision { get; set; }
        public string AsrUrl { get; set; }
        public string AsrModel { get; set; }
        public string AsrKey { get; set; }
        public bool Speak { get; set; }
        public string TtsKey { get; set; }
        public string Speaker { get; set; }
        public string TtsResource { get; set; }

        public static ModelProfile Create(bool ark) {
            return new ModelProfile {
                Name=ark?"火山方舟":"兼容接口", Kind=ark?"ark":"compatible", Vision=true,
                ChatUrl=ark?"https://ark.cn-beijing.volces.com/api/v3/chat/completions":"http://127.0.0.1:11434/v1/chat/completions",
                Model=ark?"doubao-seed-2-0-lite-260428":"", AsrModel="whisper-1",
                Speaker="zh_female_vv_uranus_bigtts", TtsResource="seed-tts-2.0"
            };
        }
    }

    public sealed class Settings {
        public string Bind { get; set; }
        public int Port { get; set; }
        public string DeviceToken { get; set; }
        public bool AllowActions { get; set; }
        public int Selected { get; set; }
        public List<ModelProfile> Profiles { get; set; }
        [ScriptIgnore] public ModelProfile Active { get { return Profiles[Selected]; } }

        internal static JavaScriptSerializer Json { get { return new JavaScriptSerializer { MaxJsonLength=4*1024*1024, RecursionLimit=40 }; } }
        internal static readonly string PathOnDisk = Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"carlink.local.json");

        internal static Settings Load() {
            if (File.Exists(PathOnDisk)) {
                var saved=Json.Deserialize<Settings>(File.ReadAllText(PathOnDisk));
                saved.Validate();
                return saved;
            }
            return new Settings {
                Bind="127.0.0.1", Port=8765, DeviceToken=NewToken(),
                Profiles=new List<ModelProfile> { ModelProfile.Create(true), ModelProfile.Create(false) }
            };
        }

        internal static string NewToken() {
            var bytes=new byte[16];
            using(var rng=RandomNumberGenerator.Create()) rng.GetBytes(bytes);
            return BitConverter.ToString(bytes).Replace("-","").ToLowerInvariant();
        }

        internal void Validate() {
            IPAddress address;
            if (!IPAddress.TryParse(Bind,out address) || address.AddressFamily!=System.Net.Sockets.AddressFamily.InterNetwork || address.Equals(IPAddress.Any))
                throw new InvalidOperationException("请选择一个实际的本机 IPv4 地址。");
            if (Port<1024 || Port>65535) throw new InvalidOperationException("端口范围为 1024–65535。");
            if(String.IsNullOrEmpty(DeviceToken) || DeviceToken.Length<16 || DeviceToken.Length>64 ||
                DeviceToken.Any(c=>!(c>='a'&&c<='z'||c>='A'&&c<='Z'||c>='0'&&c<='9'||c=='-'||c=='_')))
                throw new InvalidOperationException("设备令牌需为 16–64 个字母、数字、短横线或下划线。");
            if(Profiles==null||Profiles.Count==0||Selected<0||Selected>=Profiles.Count||Profiles.Any(p=>p==null))
                throw new InvalidOperationException("需要至少一个模型配置。");
        }

        internal Settings Snapshot() { return Json.Deserialize<Settings>(Json.Serialize(this)); }

        internal void Save() {
            Validate();
            string temp=PathOnDisk+".tmp";
            File.WriteAllText(temp,Json.Serialize(this));
            if(File.Exists(PathOnDisk)) File.Replace(temp,PathOnDisk,null); else File.Move(temp,PathOnDisk);
        }

        internal void ImportLegacy(string path) {
            var data=Json.Deserialize<Dictionary<string,object>>(File.ReadAllText(path));
            var p=ModelProfile.Create(true);
            Func<string,string> get=key=>data.ContainsKey(key)?Convert.ToString(data[key]):"";
            if(!String.IsNullOrWhiteSpace(get("ark_model"))) p.Model=get("ark_model");
            if(!String.IsNullOrWhiteSpace(get("ark_url"))) p.ChatUrl=get("ark_url");
            if(!String.IsNullOrWhiteSpace(get("tts_speaker"))) p.Speaker=get("tts_speaker");
            if(!String.IsNullOrWhiteSpace(get("tts_resource"))) p.TtsResource=get("tts_resource");
            p.ModelKey=get("ark_api_key"); p.TtsKey=get("speech_api_key"); p.Speak=!String.IsNullOrWhiteSpace(p.TtsKey);
            p.Name="已迁移的方舟配置";
            if(get("device_token").Length>=16) DeviceToken=get("device_token");
            IPAddress ip; int port;
            if(IPAddress.TryParse(get("bind"),out ip) && ip.AddressFamily==System.Net.Sockets.AddressFamily.InterNetwork && !ip.Equals(IPAddress.Any)) Bind=ip.ToString();
            if(Int32.TryParse(get("port"),out port)&&port>=1024&&port<=65535) Port=port;
            Profiles.Add(p); Selected=Profiles.Count-1; AllowActions=false;
        }
    }
}
