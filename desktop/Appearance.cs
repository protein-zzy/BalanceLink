using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace BalanceLink {
    internal sealed class Appearance : IDisposable {
        private static readonly string[] Colors={"Canvas","Panel","Text","Sidebar","Accent"};
        private readonly Window window;
        private readonly Action<string> message;
        private readonly MediaPlayer player=new MediaPlayer();
        private AppearancePreferences preferences;
        private ThemePack draft;
        private string editing;
        private bool filling;
        private byte[] shownImage, playingMusic;
        private BitmapSource cachedImage;
        private string tempMusic;

        private sealed class Choice {
            internal string Id;
            public string Label {get;set;}
        }

        internal Appearance(Window window,Action<string> message) {
            this.window=window; this.message=message;
        }

        private T Find<T>(string name) where T:class { return (T)window.FindName(name); }
        private TextBox Box(string name) { return Find<TextBox>(name); }
        private Slider Slider(string name) {return Find<Slider>(name);}
        private CheckBox MusicToggle {get{return Find<CheckBox>("MusicOn");}}
        private ComboBox Selector {get{return Find<ComboBox>("ThemeChoice");}}
        private void Status(string text) { Find<TextBlock>("ThemeStatus").Text=text; }

        private static bool BuiltIn(string id) { return id=="jade"||id=="night"||id=="sand"; }
        private static ThemePack Resolve(string id) { return BuiltIn(id)?ThemePack.Preset(id):ThemePack.Load(ThemePack.LibraryPath(id)); }

        private void Click(string name,Action action) {
            Find<Button>(name).Click+=(w,e)=>{
                try { action(); }
                catch(Exception ex) { Status(ex.Message); }
            };
        }

        internal void Connect() {
            foreach(var name in Colors) {
                Box("Theme"+name).TextChanged+=(w,e)=>Preview();
                Click(name+"Swatch",()=>PickColor(name));
            }
            Box("ThemeName").TextChanged+=(w,e)=>Preview();
            Slider("ThemeOpacity").ValueChanged+=(w,e)=>Preview();
            Slider("ThemeVolume").ValueChanged+=(w,e)=>Preview();
            MusicToggle.Checked+=(w,e)=>Preview();
            MusicToggle.Unchecked+=(w,e)=>Preview();
            Selector.SelectionChanged+=(w,e)=>{
                var item=Selector.SelectedItem as Choice;
                if(filling||item==null) return;
                try {
                    LoadDraft(item.Id,Resolve(item.Id));
                    Status("预览中。保存并应用后将在下次打开时载入。");
                } catch(Exception ex){Status(ex.Message);}
            };
            Click("SelectBackground",()=>{
                var dialog=new OpenFileDialog{Title="选择背景图",Filter="PNG 或 JPEG|*.png;*.jpg;*.jpeg"};
                if(dialog.ShowDialog(window)==true) { draft.ChooseImage(dialog.FileName); Preview(); }
            });
            Click("ClearBackground",()=>{draft.Background=null;draft.Manifest.Background=null;Preview();});
            Click("SelectMusic",()=>{
                var dialog=new OpenFileDialog{Title="选择背景音乐",Filter="MP3 或 WAV|*.mp3;*.wav"};
                if(dialog.ShowDialog(window)==true) { draft.ChooseMusic(dialog.FileName);Preview(); }
            });
            Click("ClearMusic",()=>{draft.Music=null;draft.Manifest.Music=null;Preview();});
            Click("ThemeImport",()=>{
                var dialog=new OpenFileDialog{Title="导入主题包",Filter="BalanceLink 主题包|*.cltheme"};
                if(dialog.ShowDialog(window)!=true) return;
                ThemePack imported=ThemePack.Load(dialog.FileName);
                MusicToggle.IsChecked=false;
                LoadDraft(null,imported);
                Status("已导入预览。可修改颜色和素材，再保存到主题库。");
            });
            Click("ThemeExport",()=>{
                Capture();
                ThemePack.ValidatePalette(draft.Manifest);
                var dialog=new SaveFileDialog{Title="导出主题包",FileName="BalanceLink-Theme.cltheme",Filter="BalanceLink 主题包|*.cltheme",DefaultExt=".cltheme"};
                if(dialog.ShowDialog(window)==true) {
                    draft.Save(dialog.FileName);
                    Status("已导出配色、背景图和音乐。");
                }
            });
            Click("SaveTheme",()=>Save(false));
            Click("SaveThemeCopy",()=>Save(true));
            Click("RestoreTheme",()=>{Restore();Status("已恢复上次保存的外观。");});
            player.MediaEnded+=(w,e)=>{if(playingMusic!=null){player.Position=TimeSpan.Zero;player.Play();}};
            player.MediaFailed+=(w,e)=>{ReleaseMusic(); Status("此音频无法通过 Windows 媒体解码器播放。");};
            try { preferences=ThemePack.ReadPreferences(); Restore(); }
            catch(Exception) {
                preferences=new AppearancePreferences{Theme="jade"};
                Restore();
                Status("上次保存的主题无法读取，已使用松绿主题。");
            }
        }

        private sealed class DialogOwner : System.Windows.Forms.IWin32Window {
            internal DialogOwner(Window window) { Handle=new System.Windows.Interop.WindowInteropHelper(window).Handle; }
            public IntPtr Handle {get;private set;}
        }

        private void PickColor(string name) {
            var current=(SolidColorBrush)Find<Button>(name+"Swatch").Background;
            using(var dialog=new System.Windows.Forms.ColorDialog{FullOpen=true}) {
                var color=current.Color;
                dialog.Color=System.Drawing.Color.FromArgb(color.R,color.G,color.B);
                if(dialog.ShowDialog(new DialogOwner(window))==System.Windows.Forms.DialogResult.OK)
                    Box("Theme"+name).Text=String.Format("#{0:X2}{1:X2}{2:X2}",dialog.Color.R,dialog.Color.G,dialog.Color.B);
            }
        }

        private void Restore() {
            var pack=Resolve(preferences.Theme);
            filling=true;
            try{MusicToggle.IsChecked=preferences.PlayMusic;}
            finally{filling=false;}
            LoadDraft(preferences.Theme,pack);
        }

        private void LoadDraft(string id,ThemePack pack) {
            editing=id;
            draft=pack.Copy();
            filling=true;
            try {
                var list=new List<Choice>();
                foreach(string builtin in new[]{"jade","night","sand"})
                    list.Add(new Choice{Id=builtin,Label=ThemePack.Preset(builtin).Manifest.Name+" · 内置"});
                if(Directory.Exists(ThemePack.Library)){
                    foreach(string file in Directory.EnumerateFiles(ThemePack.Library,"*.cltheme")) {
                        try {
                            string key=Path.GetFileNameWithoutExtension(file);
                            ThemePack.LibraryPath(key);
                            list.Add(new Choice{Id=key,Label=ThemePack.ReadName(file)});
                        } catch(Exception error) {
                            if(!(error is IOException || error is InvalidDataException || error is InvalidOperationException || error is ArgumentException)) throw;
                        }
                    }
                }
                Selector.ItemsSource=list;
                Selector.SelectedItem=list.FirstOrDefault(x=>x.Id==editing);
                var m=draft.Manifest;
                Box("ThemeName").Text=m.Name;
                Box("ThemeCanvas").Text=m.Canvas;
                Box("ThemePanel").Text=m.Panel;
                Box("ThemeText").Text=m.Text;
                Box("ThemeSidebar").Text=m.Sidebar;
                Box("ThemeAccent").Text=m.Accent;
                Slider("ThemeOpacity").Value=m.BackgroundOpacity;
                Slider("ThemeVolume").Value=m.MusicVolume;
            } finally {filling=false;}
            Preview();
        }

        private void Capture() {
            var m=draft.Manifest;
            m.Name=Box("ThemeName").Text.Trim();
            m.Canvas=Box("ThemeCanvas").Text.Trim().ToUpperInvariant();
            m.Panel=Box("ThemePanel").Text.Trim().ToUpperInvariant();
            m.Text=Box("ThemeText").Text.Trim().ToUpperInvariant();
            m.Sidebar=Box("ThemeSidebar").Text.Trim().ToUpperInvariant();
            m.Accent=Box("ThemeAccent").Text.Trim().ToUpperInvariant();
            m.BackgroundOpacity=Slider("ThemeOpacity").Value;
            m.MusicVolume=Slider("ThemeVolume").Value;
        }

        private void Preview() {
            if(filling||draft==null) return;
            Capture();
            var m=draft.Manifest;
            Find<TextBlock>("BackgroundFile").Text=draft.Background==null?"未添加背景":"已添加 "+m.Background;
            Find<TextBlock>("MusicFile").Text=draft.Music==null?"未添加音乐":"已添加 "+m.Music;
            Find<TextBlock>("OpacityLabel").Text="背景强度 "+m.BackgroundOpacity.ToString("P0");
            Find<TextBlock>("VolumeLabel").Text="音乐音量 "+m.MusicVolume.ToString("P0");
            UpdateMusic();
            try {
                ThemePack.ValidatePalette(m);
                ApplyColors(window,m);
                if(!Object.ReferenceEquals(shownImage,draft.Background)) {
                    cachedImage=draft.GetBackground();
                    shownImage=draft.Background;
                }
                var image=Find<Image>("WorkspaceBackground");
                image.Source=cachedImage; image.Opacity=m.BackgroundOpacity;
                var swatches=new[]{m.Canvas,m.Panel,m.Text,m.Sidebar,m.Accent};
                for(int i=0;i<Colors.Length;i++) Find<Button>(Colors[i]+"Swatch").Background=Brush(ThemePack.ParseColor(swatches[i]));
                Status("预览中 · "+m.Name);
            } catch(Exception ex) {Status(ex.Message);}
        }

        private void Save(bool copy) {
            Capture();
            ThemePack.ValidatePalette(draft.Manifest);
            string id=editing;
            bool untouchedPreset=BuiltIn(id)&&draft.Background==null&&draft.Music==null&&
                Settings.Json.Serialize(ThemePack.Preset(id).Manifest)==Settings.Json.Serialize(draft.Manifest);
            if(copy||!untouchedPreset) {
                if(copy||id==null||BuiltIn(id)) id=Guid.NewGuid().ToString("N");
                Directory.CreateDirectory(ThemePack.Library);
                draft.Save(ThemePack.LibraryPath(id));
            }
            var saved=new AppearancePreferences{Theme=id,PlayMusic=MusicToggle.IsChecked==true};
            ThemePack.WritePreferences(saved);
            preferences=saved;
            LoadDraft(id,draft);
            Status("已保存并应用 · "+draft.Manifest.Name);
            message("外观已保存。中转服务保持当前运行状态。");
        }

        private void UpdateMusic() {
            var bytes=MusicToggle.IsChecked==true?draft.Music:null;
            if(!Object.ReferenceEquals(bytes,playingMusic)) {
                ReleaseMusic();
                if(bytes!=null) {
                    tempMusic=Path.Combine(Path.GetTempPath(),"carlink-theme-"+Guid.NewGuid().ToString("N")+Path.GetExtension(draft.Manifest.Music));
                    try {
                        File.WriteAllBytes(tempMusic,bytes);
                        player.Open(new Uri(tempMusic,UriKind.Absolute));
                        playingMusic=bytes;
                        player.Play();
                    } catch(Exception ex) {ReleaseMusic();Status("无法播放主题音乐 · "+ex.GetType().Name);}
                }
            }
            player.Volume=draft.Manifest.MusicVolume;
        }

        private void ReleaseMusic() {
            player.Close();
            playingMusic=null;
            if(tempMusic==null) return;
            try {File.Delete(tempMusic);} catch(IOException) {} catch(UnauthorizedAccessException) {}
            tempMusic=null;
        }

        public void Dispose() { ReleaseMusic(); }

        private static SolidColorBrush Brush(Color color) { var result=new SolidColorBrush(color);result.Freeze();return result; }
        internal static void ApplyColors(Window window,ThemeManifest theme) {
            var canvas=ThemePack.ParseColor(theme.Canvas);
            var panel=ThemePack.ParseColor(theme.Panel);
            var text=ThemePack.ParseColor(theme.Text);
            var sidebar=ThemePack.ParseColor(theme.Sidebar);
            var accent=ThemePack.ParseColor(theme.Accent);
            var sideText=ThemePack.ContrastText(sidebar);
            var resources=new Dictionary<string,Color>{
                {"Canvas",canvas},{"Panel",panel},{"Text",text},{"Sidebar",sidebar},{"Accent",accent},
                {"Muted",ThemePack.Mix(text,panel,.18)},{"Input",ThemePack.Mix(panel,text,.035)},
                {"InputBorder",ThemePack.Mix(panel,text,.40)},{"Border",ThemePack.Mix(panel,text,.17)},
                {"Button",ThemePack.Mix(panel,accent,.12)},{"AccentText",ThemePack.ContrastText(accent)},
                {"SideText",sideText},{"SideMuted",ThemePack.Mix(sideText,sidebar,.24)},
                {"Nav",ThemePack.Mix(sidebar,sideText,.075)},{"NavActive",ThemePack.Mix(sidebar,accent,.29)},
                {"NavBorder",ThemePack.Mix(sidebar,sideText,.18)}
            };
            foreach(var pair in resources) window.Resources["Theme."+pair.Key]=Brush(pair.Value);
            window.Resources[SystemColors.HighlightBrushKey]=Brush(accent);
            window.Resources[SystemColors.HighlightTextBrushKey]=Brush(ThemePack.ContrastText(accent));
        }
    }
}
