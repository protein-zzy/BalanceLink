using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace BalanceLink {
    public sealed class ThemeManifest {
        public int Version { get; set; }
        public string Name { get; set; }
        public string Canvas { get; set; }
        public string Panel { get; set; }
        public string Text { get; set; }
        public string Sidebar { get; set; }
        public string Accent { get; set; }
        public string Background { get; set; }
        public double BackgroundOpacity { get; set; }
        public string Music { get; set; }
        public double MusicVolume { get; set; }
    }

    public sealed class AppearancePreferences {
        public string Theme { get; set; }
        public bool PlayMusic { get; set; }
    }

    internal sealed class ThemePack {
        private const int ImageMax=12*1024*1024, MusicMax=25*1024*1024;
        private static readonly string Home=AppDomain.CurrentDomain.BaseDirectory;
        internal static readonly string Library=Path.Combine(Home,"theme-library");
        private static readonly string PreferencesPath=Path.Combine(Home,"appearance.local.json");
        internal ThemeManifest Manifest;
        internal byte[] Background, Music;

        internal static ThemePack Preset(string id) {
            switch(id) {
                case "night": return Palette("深海","#111D2C","#1A293B","#EAF4FF","#0D1725","#67C8DF");
                case "sand": return Palette("暖砂","#F8F2E8","#FFF9F0","#31271D","#402C21","#925328");
                default: return Palette("松绿","#F3F6F5","#FFFFFF","#172825","#152B27","#16644F");
            }
        }

        private static ThemePack Palette(string name,string canvas,string panel,string text,string sidebar,string accent) {
            return new ThemePack {Manifest=new ThemeManifest {
                Version=1,Name=name,Canvas=canvas,Panel=panel,Text=text,Sidebar=sidebar,Accent=accent,
                BackgroundOpacity=.24,MusicVolume=.25
            }};
        }

        internal ThemePack Copy() {
            return new ThemePack {Manifest=Settings.Json.Deserialize<ThemeManifest>(Settings.Json.Serialize(Manifest)),Background=Background,Music=Music};
        }

        internal static Color ParseColor(string hex) {
            if(!Regex.IsMatch(hex??"","^#[0-9A-Fa-f]{6}$"))
                throw new InvalidDataException("颜色使用 #RRGGBB 格式，例如 #16644F。");
            return (Color)ColorConverter.ConvertFromString(hex);
        }

        internal static double Contrast(Color a,Color b) {
            double x=Luminance(a), y=Luminance(b);
            return (Math.Max(x,y)+.05)/(Math.Min(x,y)+.05);
        }

        private static double Linear(byte value) {
            double n=value/255.0;
            return n<=.04045?n/12.92:Math.Pow((n+.055)/1.055,2.4);
        }

        private static double Luminance(Color c) { return .2126*Linear(c.R)+.7152*Linear(c.G)+.0722*Linear(c.B); }

        internal static Color Mix(Color a,Color b,double strength) {
            return Color.FromRgb((byte)(a.R+(b.R-a.R)*strength),(byte)(a.G+(b.G-a.G)*strength),(byte)(a.B+(b.B-a.B)*strength));
        }
        internal static Color ContrastText(Color c) { return Contrast(Colors.White,c)>=Contrast(Colors.Black,c)?Colors.White:Colors.Black; }

        internal static void ValidatePalette(ThemeManifest m) {
            if(m==null||m.Version!=1) throw new InvalidDataException("此主题包的版本不受支持。");
            if(String.IsNullOrWhiteSpace(m.Name)||m.Name.Length>48||m.Name.Any(Char.IsControl))
                throw new InvalidDataException("主题名称需为 1 至 48 个字符。");
            var canvas=ParseColor(m.Canvas); var panel=ParseColor(m.Panel); var text=ParseColor(m.Text);
            ParseColor(m.Sidebar); ParseColor(m.Accent);
            if(Contrast(canvas,text)<4.5||Contrast(panel,text)<4.5)
                throw new InvalidDataException("正文与底色、面板的对比度均需达到 4.5:1。");
            if(Double.IsNaN(m.BackgroundOpacity)||Double.IsNaN(m.MusicVolume)||
               m.BackgroundOpacity<0||m.BackgroundOpacity>.4||m.MusicVolume<0||m.MusicVolume>1)
                throw new InvalidDataException("背景透明度范围为 0–40%，音乐音量范围为 0–100%。");
        }

        internal static AppearancePreferences ReadPreferences() {
            if(!File.Exists(PreferencesPath)) return new AppearancePreferences {Theme="jade"};
            var result=Settings.Json.Deserialize<AppearancePreferences>(File.ReadAllText(PreferencesPath));
            if(result==null) throw new InvalidDataException("外观设置为空。");
            return result;
        }

        internal static void WritePreferences(AppearancePreferences preferences) {
            AtomicWrite(PreferencesPath,Encoding.UTF8.GetBytes(Settings.Json.Serialize(preferences)));
        }

        internal static string LibraryPath(string id) {
            Guid guid;
            if(!Guid.TryParseExact(id,"N",out guid)) throw new InvalidDataException("主题标识无效。");
            return Path.Combine(Library,id+".cltheme");
        }

        internal static string ReadName(string path) {
            if(new FileInfo(path).Length>ImageMax+MusicMax+1024*1024) throw new InvalidDataException("主题包过大。");
            using(var archive=ZipFile.OpenRead(path)) {
                var entry=archive.GetEntry("theme.json");
                if(entry==null) throw new InvalidDataException("主题包缺少清单。");
                var manifest=Settings.Json.Deserialize<ThemeManifest>(Encoding.UTF8.GetString(ReadEntry(entry,8192)).TrimStart('\uFEFF'));
                ValidatePalette(manifest);
                return manifest.Name;
            }
        }

        internal static ThemePack Load(string path) {
            var f=new FileInfo(path);
            if(f.Length>ImageMax+MusicMax+1024*1024) throw new InvalidDataException("主题包超过 38 MiB。");
            using(var archive=ZipFile.OpenRead(path)) {
                if(archive.Entries.Count<1||archive.Entries.Count>3) throw new InvalidDataException("主题包只能包含清单和所引用的素材。");
                var items=new Dictionary<string,ZipArchiveEntry>(StringComparer.Ordinal);
                foreach(var entry in archive.Entries) {
                    if(!Regex.IsMatch(entry.FullName,@"^(theme\.json|background\.(png|jpg|jpeg)|music\.(mp3|wav))$") ||
                       items.ContainsKey(entry.FullName)) throw new InvalidDataException("主题包包含未知路径或重复文件。");
                    items.Add(entry.FullName,entry);
                }
                ZipArchiveEntry root;
                if(!items.TryGetValue("theme.json",out root)) throw new InvalidDataException("主题包缺少 theme.json。");
                var manifest=Settings.Json.Deserialize<ThemeManifest>(Encoding.UTF8.GetString(ReadEntry(root,8192)).TrimStart('\uFEFF'));
                ValidatePalette(manifest);
                var result=new ThemePack {Manifest=manifest};
                if(!String.IsNullOrEmpty(manifest.Background)) result.Background=ReadAsset(items,manifest.Background,"background",ImageMax);
                if(!String.IsNullOrEmpty(manifest.Music)) result.Music=ReadAsset(items,manifest.Music,"music",MusicMax);
                if(items.Count!=1+(result.Background!=null?1:0)+(result.Music!=null?1:0))
                    throw new InvalidDataException("主题包存在未引用的素材。");
                result.ValidateAssets();
                return result;
            }
        }

        private static byte[] ReadAsset(Dictionary<string,ZipArchiveEntry> items,string name,string prefix,int max) {
            ZipArchiveEntry asset;
            if(!name.StartsWith(prefix+".",StringComparison.Ordinal)||!items.TryGetValue(name,out asset))
                throw new InvalidDataException("缺少主题清单引用的素材。");
            return ReadEntry(asset,max);
        }

        private static byte[] ReadEntry(ZipArchiveEntry entry,int max) {
            if(entry.Length<=0||entry.Length>max) throw new InvalidDataException("主题素材超过大小上限或为空。");
            using(var input=entry.Open()) return ReadBounded(input,max);
        }

        private static byte[] ReadBounded(Stream stream,int limit) {
            using(var data=new MemoryStream()) {
                byte[] buf=new byte[8192]; int n;
                while((n=stream.Read(buf,0,buf.Length))>0) {
                    if(data.Length+n>limit) throw new InvalidDataException("素材超过主题包允许的大小。");
                    data.Write(buf,0,n);
                }
                return data.ToArray();
            }
        }

        internal void ChooseImage(string path) {
            string extension=Path.GetExtension(path).ToLowerInvariant();
            if(extension!=".png"&&extension!=".jpg"&&extension!=".jpeg") throw new InvalidDataException("背景图支持 PNG 和 JPEG。");
            byte[] data; using(var stream=File.OpenRead(path)) data=ReadBounded(stream,ImageMax);
            Decode(data,extension);
            Manifest.Background="background"+extension;
            Background=data;
        }

        internal void ChooseMusic(string path) {
            string extension=Path.GetExtension(path).ToLowerInvariant();
            if(extension!=".mp3"&&extension!=".wav") throw new InvalidDataException("音乐支持 MP3 和 WAV。");
            byte[] data; using(var stream=File.OpenRead(path)) data=ReadBounded(stream,MusicMax);
            ValidateMusic(data,extension);
            Manifest.Music="music"+extension;
            Music=data;
        }

        internal BitmapSource GetBackground() {
            return Background==null?null:Decode(Background,Path.GetExtension(Manifest.Background));
        }

        private static BitmapSource Decode(byte[] bytes,string extension) {
            bool png=Starts(bytes,new byte[]{137,80,78,71,13,10,26,10});
            bool jpeg=Starts(bytes,new byte[]{255,216,255});
            if(!(extension==".png"&&png || (extension==".jpg"||extension==".jpeg")&&jpeg))
                throw new InvalidDataException("背景文件与 PNG 或 JPEG 格式不符。");
            using(var data=new MemoryStream(bytes)) {
                var meta=BitmapDecoder.Create(data,BitmapCreateOptions.DelayCreation,BitmapCacheOption.None);
                var frame=meta.Frames[0];
                if(frame.PixelWidth<1||frame.PixelHeight<1||frame.PixelWidth>4096||frame.PixelHeight>4096)
                    throw new InvalidDataException("背景图每边最多 4096 像素。");
                int width=frame.PixelWidth,height=frame.PixelHeight;
                data.Position=0;
                var image=new BitmapImage(); image.BeginInit();
                image.CacheOption=BitmapCacheOption.OnLoad;
                if(width>=height&&width>1920) image.DecodePixelWidth=1920;
                if(height>width&&height>1920) image.DecodePixelHeight=1920;
                image.StreamSource=data; image.EndInit(); image.Freeze();
                return image;
            }
        }

        private static bool Starts(byte[] data,byte[] tag) { return data.Length>=tag.Length && tag.SequenceEqual(data.Take(tag.Length)); }
        private static void ValidateMusic(byte[] bytes,string extension) {
            bool mp3=bytes.Length>10&&(Starts(bytes,new byte[]{73,68,51})||bytes[0]==0xff&&(bytes[1]&0xe0)==0xe0);
            bool wav=bytes.Length>=44&&Starts(bytes,new byte[]{82,73,70,70})&&Encoding.ASCII.GetString(bytes,8,4)=="WAVE";
            if(!(extension==".mp3"&&mp3||extension==".wav"&&wav)) throw new InvalidDataException("音乐文件与 MP3 或 WAV 格式不符。");
        }

        internal void ValidateAssets() {
            if(Background!=null) Decode(Background,Path.GetExtension(Manifest.Background));
            if(Music!=null) ValidateMusic(Music,Path.GetExtension(Manifest.Music));
        }

        internal void Save(string path) {
            ValidatePalette(Manifest);
            ValidateAssets();
            if(Background==null) Manifest.Background=null;
            if(Music==null) Manifest.Music=null;
            using(var data=new MemoryStream()) {
                using(var zip=new ZipArchive(data,ZipArchiveMode.Create,true)) {
                    Add(zip,"theme.json",Encoding.UTF8.GetBytes(Settings.Json.Serialize(Manifest)));
                    if(Background!=null) Add(zip,Manifest.Background,Background);
                    if(Music!=null) Add(zip,Manifest.Music,Music);
                }
                AtomicWrite(path,data.ToArray());
            }
        }

        private static void Add(ZipArchive zip,string name,byte[] bytes) {
            using(var stream=zip.CreateEntry(name,CompressionLevel.Optimal).Open()) stream.Write(bytes,0,bytes.Length);
        }

        private static void AtomicWrite(string path,byte[] data) {
            string temp=path+"."+Guid.NewGuid().ToString("N")+".tmp";
            try {
                File.WriteAllBytes(temp,data);
                if(File.Exists(path)) File.Replace(temp,path,null); else File.Move(temp,path);
            } finally { if(File.Exists(temp)) File.Delete(temp); }
        }
    }
}
