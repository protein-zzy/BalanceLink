using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Markup;
using Microsoft.Win32;

namespace BalanceLink {
    internal static class Program {
        [STAThread]
        private static int Main(string[] args) {
            if(args.Length==2 && args[0]=="--self-test") return SelfTest.Run(args[1]);
            if(args.Length==2 && args[0]=="--build-theme-example") { ThemeExamples.Create().Save(args[1]); return 0; }
            if(args.Length==2 && args[0]=="--migrate") {
                var settings=Settings.Load();
                settings.ImportLegacy(args[1]);
                settings.Save();
                return 0;
            }
            var application=new Application();
            try {
                Window window;
                using(var view=Assembly.GetExecutingAssembly().GetManifestResourceStream("MainWindow.xaml"))
                    window=(Window)XamlReader.Load(view);
                var dashboard=new Dashboard(window);
                dashboard.Connect();
                if(args.Length==1 && (args[0]=="--start-local"||args[0]=="--start-model"))
                    window.Loaded+=(sender,e)=>dashboard.StartFromLaunch(args[0]=="--start-local");
                return application.Run(window);
            } catch(Exception error) {
                MessageBox.Show(error.Message,"BalanceLink",MessageBoxButton.OK,MessageBoxImage.Error);
                return 1;
            }
        }
    }

    internal sealed class Dashboard {
        private readonly Window window;
        private readonly Settings settings;
        private readonly Queue<string> entries=new Queue<string>();
        private Gateway gateway;
        private Appearance appearance;
        private bool filling;
        private int editing;

        internal Dashboard(Window shell) { window=shell; settings=Settings.Load(); }

        private T Find<T>(string name) where T:class { return (T)window.FindName(name); }
        private TextBox Box(string name) { return Find<TextBox>(name); }
        private TextBlock Label(string name) { return Find<TextBlock>(name); }
        private ComboBox Combo(string name) { return Find<ComboBox>(name); }
        private Button Button(string name) { return Find<Button>(name); }
        private string Secret(string name) { return Find<PasswordBox>(name).Password; }
        private void Secret(string name,string value) { Find<PasswordBox>(name).Password=value??""; }
        private bool Check(string name) { return Find<CheckBox>(name).IsChecked==true; }
        private void Check(string name,bool on) { Find<CheckBox>(name).IsChecked=on; }

        private void Click(string name,Action action) {
            Button(name).Click+=(sender,e)=>{
                try { action(); }
                catch(Exception error) { Message(error is SocketException ? "无法绑定端口，请确认地址当前可用且端口未被其他程序占用。" : error.Message); }
            };
        }
        private void Message(string message) { Label("Message").Text=message; }
        private void Log(string message) {
            if(!window.Dispatcher.CheckAccess()) {
                if(!window.Dispatcher.HasShutdownStarted) window.Dispatcher.BeginInvoke(new Action(()=>Log(message)));
                return;
            }
            entries.Enqueue(DateTime.Now.ToString("HH:mm:ss")+"  "+message);
            while(entries.Count>300) entries.Dequeue();
            var box=Box("Log"); box.Text=String.Join(Environment.NewLine,entries); box.ScrollToEnd();
        }

        internal void Connect() {
            FillNetwork();
            FillProfiles();
            appearance=new Appearance(window,Message);
            appearance.Connect();
            Show("OverviewPage","中转服务","连接 ESP32，处理录音、照片和设备回复。");
            RefreshState();
            Click("OverviewNav",()=>Show("OverviewPage","中转服务","连接 ESP32，处理录音、照片和设备回复。"));
            Click("ModelNav",()=>Show("ModelPage","模型配置","保存多套配置，按当前设备选用。"));
            Click("LogsNav",()=>Show("LogsPage","运行记录","检查局域网设备和模型请求。"));
            Click("AppearanceNav",()=>Show("AppearancePage","外观","编辑界面配色和背景素材，或分享整套主题包。"));
            Click("CopyUrl",()=>{ Clipboard.SetText(Box("DeviceUrl").Text); Message("已复制 ESP32 服务地址。"); });
            Click("CopyToken",()=>{ Clipboard.SetText(Secret("Token")); Message("已复制设备令牌。"); });
            Click("NewToken",()=>{ Secret("Token",Settings.NewToken()); Message("已生成令牌。保存后请在 ESP32 配网页同步更新。"); });
            Click("SaveNetwork",Save);
            Click("SaveProfile",Save);
            Click("Start",Start);
            Click("Stop",Stop);
            Click("CopyLog",()=>{ if(entries.Count>0) Clipboard.SetText(Box("Log").Text); Message("运行记录已复制。"); });
            Click("ClearLog",()=>{ entries.Clear(); Box("Log").Clear(); Message("已清空窗口中的运行记录。"); });
            Click("NewProfile",()=>{
                CaptureProfile();
                var model=ModelProfile.Create(false); model.Name="配置 "+(settings.Profiles.Count+1);
                settings.Profiles.Add(model); settings.Selected=settings.Profiles.Count-1; FillProfiles();
                FocusManager();
            });
            Click("RemoveProfile",()=>{
                if(settings.Profiles.Count<=1) throw new InvalidOperationException("至少保留一个模型配置。");
                settings.Profiles.RemoveAt(editing); settings.Selected=Math.Min(editing,settings.Profiles.Count-1);
                FillProfiles(); Save();
            });
            Click("ImportLegacy",()=>{
                var file=new OpenFileDialog { Filter="JSON 配置 (*.json)|*.json",Title="选择旧版 gateway.local.json" };
                if(file.ShowDialog(window)!=true) return;
                CaptureProfile();
                settings.ImportLegacy(file.FileName);
                settings.Save();
                FillNetwork(); FillProfiles();
                Message("已迁移旧配置和设备令牌。");
            });
            Button("CheckModel").Click+=async (sender,e)=>await CheckModel();
            Combo("Profiles").SelectionChanged+=(sender,e)=>{
                if(filling||Combo("Profiles").SelectedIndex<0||Combo("Profiles").SelectedIndex==editing) return;
                CaptureProfile();
                settings.Selected=Combo("Profiles").SelectedIndex;
                FillProfiles();
                Message("已切换模型。保存后应用于下一次启动。");
            };
            Combo("Kind").SelectionChanged+=(sender,e)=>Find<StackPanel>("AsrSection").Visibility=Combo("Kind").SelectedIndex==0?Visibility.Collapsed:Visibility.Visible;
            Box("Port").TextChanged+=(sender,e)=>UpdateUrl();
            Combo("Bind").AddHandler(TextBox.TextChangedEvent,new TextChangedEventHandler((sender,e)=>UpdateUrl()));
            Combo("Bind").SelectionChanged+=(sender,e)=>window.Dispatcher.BeginInvoke(new Action(UpdateUrl));
            CheckBox test=Find<CheckBox>("TestMode");
            test.Checked+=(sender,e)=>RefreshState(); test.Unchecked+=(sender,e)=>RefreshState();
            window.Closing+=(sender,e)=>{ if(gateway!=null) gateway.Dispose(); appearance.Dispose(); };
        }

        private void FocusManager() { Box("ProfileName").Focus(); Box("ProfileName").SelectAll(); }
        private void Show(string page,string title,string caption) {
            foreach(string view in new[]{"OverviewPage","ModelPage","LogsPage","AppearancePage"})
                Find<FrameworkElement>(view).Visibility=view==page?Visibility.Visible:Visibility.Collapsed;
            Label("PageTitle").Text=title; Label("PageCaption").Text=caption;
            string selected=page=="OverviewPage"?"OverviewNav":page=="ModelPage"?"ModelNav":page=="LogsPage"?"LogsNav":"AppearanceNav";
            foreach(string name in new[]{"OverviewNav","ModelNav","LogsNav","AppearanceNav"}) {
                Button(name).SetResourceReference(Control.BackgroundProperty,name==selected?"Theme.NavActive":"Theme.Nav");
                Button(name).FontWeight=name==selected?FontWeights.SemiBold:FontWeights.Normal;
            }
        }

        private void FillNetwork() {
            var addresses=new List<string>{"127.0.0.1"};
            foreach(var card in NetworkInterface.GetAllNetworkInterfaces().Where(x=>x.OperationalStatus==OperationalStatus.Up)) {
                foreach(var ip in card.GetIPProperties().UnicastAddresses) {
                    if(ip.Address.AddressFamily!=AddressFamily.InterNetwork||IPAddress.IsLoopback(ip.Address)) continue;
                    var bytes=ip.Address.GetAddressBytes();
                    if(bytes[0]==169&&bytes[1]==254) continue;
                    addresses.Add(ip.Address.ToString());
                }
            }
            Combo("Bind").ItemsSource=addresses.Distinct().ToList();
            Combo("Bind").Text=settings.Bind;
            Box("Port").Text=settings.Port.ToString();
            Secret("Token",settings.DeviceToken);
            Check("Actions",settings.AllowActions);
            UpdateUrl();
        }

        private void UpdateUrl() {
            Box("DeviceUrl").Text="http://"+Combo("Bind").Text.Trim()+":"+Box("Port").Text.Trim()+"/v1/assist";
        }

        private void FillProfiles() {
            filling=true;
            try {
                editing=settings.Selected;
                var p=settings.Active;
                Combo("Profiles").ItemsSource=settings.Profiles.Select(x=>x.Name).ToList();
                Combo("Profiles").SelectedIndex=editing;
                Box("ProfileName").Text=p.Name;
                Combo("Kind").SelectedIndex=p.Kind=="ark"?0:1;
                Find<StackPanel>("AsrSection").Visibility=p.Kind=="ark"?Visibility.Collapsed:Visibility.Visible;
                Box("ChatUrl").Text=p.ChatUrl; Box("ModelId").Text=p.Model; Secret("ModelKey",p.ModelKey);
                Box("AsrUrl").Text=p.AsrUrl; Box("AsrModel").Text=p.AsrModel; Secret("AsrKey",p.AsrKey);
                Check("Vision",p.Vision);
                Check("Speak",p.Speak); Secret("TtsKey",p.TtsKey);
                Box("Speaker").Text=p.Speaker; Box("TtsResource").Text=p.TtsResource;
                Label("SelectedModel").Text="当前模型配置    "+p.Name;
            } finally { filling=false; }
        }

        private void CaptureProfile() {
            var p=settings.Profiles[editing];
            p.Name=Box("ProfileName").Text.Trim();
            if(p.Name.Length==0) p.Name="配置 "+(editing+1);
            p.Kind=Combo("Kind").SelectedIndex==0?"ark":"compatible";
            p.ChatUrl=Box("ChatUrl").Text.Trim(); p.Model=Box("ModelId").Text.Trim(); p.ModelKey=Secret("ModelKey").Trim();
            p.AsrUrl=Box("AsrUrl").Text.Trim(); p.AsrModel=Box("AsrModel").Text.Trim(); p.AsrKey=Secret("AsrKey").Trim();
            p.Vision=Check("Vision"); p.Speak=Check("Speak"); p.TtsKey=Secret("TtsKey").Trim();
            p.Speaker=Box("Speaker").Text.Trim(); p.TtsResource=Box("TtsResource").Text.Trim();
        }

        private void Save() {
            CaptureProfile();
            settings.Bind=Combo("Bind").Text.Trim();
            int port; if(!Int32.TryParse(Box("Port").Text,out port)) throw new InvalidOperationException("请输入有效的端口。");
            settings.Port=port;
            settings.DeviceToken=Secret("Token").Trim(); settings.AllowActions=Check("Actions");
            settings.Save();
            FillProfiles();
            Message(gateway==null?"已保存到程序文件夹。":"已保存。重新启动服务后应用。");
        }

        private void Start() {
            if(gateway!=null) return;
            Save();
            bool test=Check("TestMode");
            if(!test) {
                var p=settings.Active;
                Providers.Endpoint(p.ChatUrl);
                if(String.IsNullOrWhiteSpace(p.Model)) throw new InvalidOperationException("请先填写模型 ID，或启用本机测试模式。");
                if(p.Kind!="ark") { Providers.Endpoint(p.AsrUrl); if(String.IsNullOrWhiteSpace(p.AsrModel)) throw new InvalidOperationException("请先填写转写模型。"); }
                if(p.Kind=="ark"&&String.IsNullOrWhiteSpace(p.ModelKey)) throw new InvalidOperationException("请先填写方舟 Key，或启用本机测试模式。");
                if(p.Speak&&String.IsNullOrWhiteSpace(p.TtsKey)) throw new InvalidOperationException("播报已启用，请填写豆包语音 Key。");
            }
            gateway=new Gateway(settings,test,Log);
            Log("正在监听 "+Box("DeviceUrl").Text+(test?" · 本机测试":" · "+settings.Active.Name));
            Message("服务已启动。");
            RefreshState();
        }

        internal void StartFromLaunch(bool local) {
            Check("TestMode",local);
            try { Start(); }
            catch(Exception error) { Message("服务未启动 · "+error.Message); }
        }

        private void Stop() {
            if(gateway==null) return;
            gateway.Dispose(); gateway=null;
            Message("服务已停止。"); Log("监听已停止。"); RefreshState();
        }

        private void RefreshState() {
            bool running=gateway!=null;
            Button("Start").IsEnabled=!running; Button("Stop").IsEnabled=running;
            Find<CheckBox>("TestMode").IsEnabled=!running;
            Find<CheckBox>("Actions").IsEnabled=!Check("TestMode");
            Label("StateText").Text=running?(Check("TestMode")?"●  本机测试":"●  服务运行中"):"●  已停止";
        }

        private async Task CheckModel() {
            CaptureProfile();
            ModelProfile p=settings.Snapshot().Active;
            Button("CheckModel").IsEnabled=false;
            Message("正在发送一条文本连通测试…");
            try {
                using(var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(20))) {
                    string result=await Task.Run(()=>Providers.Test(p,timeout.Token));
                    Log("模型文本测试通过 · "+p.Name);
                    Message("模型文本测试成功："+result);
                }
            } catch(Exception error) { Message("模型测试失败 · "+Gateway.SafeError(error)); }
            finally { Button("CheckModel").IsEnabled=true; }
        }
    }
}
