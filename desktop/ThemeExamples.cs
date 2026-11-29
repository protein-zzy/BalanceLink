using System;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace BalanceLink {
    internal static class ThemeExamples {
        internal static ThemePack Create() {
            var pack=ThemePack.Preset("night");
            pack.Manifest.Name="潮汐蓝";
            pack.Manifest.Background="background.png";
            pack.Manifest.BackgroundOpacity=.32;
            pack.Manifest.Music="music.wav";
            pack.Manifest.MusicVolume=.18;
            pack.Background=CoastPattern();
            pack.Music=CoastMusic();
            return pack;
        }

        private static byte[] CoastPattern() {
            const int w=960,h=580;
            byte[] pixels=new byte[w*h*4];
            var a=Color.FromRgb(8,29,60);
            var b=Color.FromRgb(39,144,160);
            for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
                double dx=x/(double)w-.72,dy=y/(double)h-.25;
                double wave=.5+.5*Math.Sin(x*.008+y*.016+1.2*Math.Sin(y*.009));
                double mix=Math.Min(1,.12+.53*Math.Exp(-6*(dx*dx+dy*dy))+.16*wave);
                Color c=ThemePack.Mix(a,b,mix);
                int i=(y*w+x)*4;
                pixels[i]=c.B;pixels[i+1]=c.G;pixels[i+2]=c.R;pixels[i+3]=255;
            }
            var bitmap=BitmapSource.Create(w,h,96,96,PixelFormats.Bgra32,null,pixels,w*4);
            var png=new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(bitmap));
            using(var output=new MemoryStream()){png.Save(output);return output.ToArray();}
        }

        private static byte[] CoastMusic() {
            // These integer frequencies make a seamless eight-second loop.
            var pcm=new byte[8*16000*2];
            var notes=new[]{98,147,196,247,294};
            for(int i=0;i<pcm.Length/2;i++){
                double t=i/16000.0;
                double value=0;
                for(int j=0;j<notes.Length;j++) {
                    double envelope=.55+.35*Math.Cos(2*Math.PI*t*(j%2+1)/8+j*1.1);
                    value+=Math.Sin(2*Math.PI*t*notes[j])*envelope*720/(j+1);
                }
                short sample=(short)value;
                pcm[i*2]=(byte)sample;pcm[i*2+1]=(byte)(sample>>8);
            }
            return Providers.Wav(pcm);
        }
    }
}
