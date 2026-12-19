using System.Text.Json;

namespace Outbreak.Launcher;

internal static class KeyboardInputTests {
    internal static void Run(Action<bool,string> check) {
        var bindings=InputMapping.KeyboardDefaults();
        Pad Keys(params int[] keys)=>InputMapping.Keyboard(bindings,keys.Contains);
        foreach (var (key,button) in new (int,ushort)[]{('W',1),('S',2),('A',4),('D',8)}) {
            var pad=Keys(key);
            check(pad==new Pad(button),"keyboard D-pad sends only its digital button: "+(char)key);
        }
        check(Keys('W','D')==new Pad(9)&&Keys('S','A')==new Pad(6),"keyboard diagonals keep the left stick neutral");
        check(Keys('W','S')==new Pad()&&Keys('A','D')==new Pad()&&Keys('W','S','A','D')==new Pad(),"opposite digital directions cancel");
        foreach (var (key,x,y) in new (int,short,short)[]{(38,0,32767),(40,0,-32768),(37,-32768,0),(39,32767,0)})
            check(Keys(key)==new Pad(RX:x,RY:y),"right-stick key is independent from movement: "+key);
        check(Keys(37,39,38,40)==new Pad(),"opposite right-stick directions cancel");
        check(Keys('W',38)==new Pad(1,RY:32767),"distinct movement and voice keys can be pressed together");
        check(Keys('3','4',32)==new Pad(0x1000,255,255),"keyboard triggers and face buttons remain unchanged");
        foreach (var (action,key,button) in new (string,int,ushort)[]{("Up",38,1),("Down",40,2),("Left",37,4),("Right",39,8)}) {
            var cleared=InputMapping.BindKeyboard(bindings,action,key);
            check(cleared.Length==1&&cleared[0].StartsWith("Camera")&&Keys(key)==new Pad(button),"remapping arrows to D-pad clears the previous voice binding: "+action);
        }
        check(Keys('W','S','A','D')==new Pad(),"previous WASD bindings stop producing movement after remap");
        var saved=JsonSerializer.Deserialize<Dictionary<string,int>>(JsonSerializer.Serialize(bindings))!;
        check(InputMapping.Keyboard(saved,key=>key==38)==new Pad(1),"saved arrow remap retains digital movement without voice commands");
        check(InputMapping.BindKeyboard(bindings,"Up",38).Length==0&&Keys(38)==new Pad(1),"recapturing the current key keeps its binding");
        InputMapping.BindKeyboard(bindings,"CameraUp",38);
        check(bindings["Up"]==0&&Keys(38)==new Pad(RY:32767),"remapping back to right stick releases conflicting D-pad input");
        InputMapping.BindKeyboard(bindings,"CameraUp",0);
        check(Keys(38)==new Pad(),"clearing a voice binding releases its right-stick input");
        check(Keys()==new Pad(),"key release clears all keyboard input");
        bindings["Start"]=13;
        check(Keys(13,17)==new Pad()&&Keys(13,162)==new Pad()&&Keys(13,163)==new Pad(),"fullscreen chord cannot press Start");
        string before=JsonSerializer.Serialize(bindings);
        foreach (int invalid in new[]{-1,256}) {
            bool rejected=false;try{InputMapping.BindKeyboard(bindings,"Up",invalid);}catch(ArgumentOutOfRangeException){rejected=true;}
            check(rejected&&JsonSerializer.Serialize(bindings)==before,"invalid virtual key cannot change saved bindings");
        }
        bool unknown=false;try{InputMapping.BindKeyboard(bindings,"not-an-action",65);}catch(ArgumentException){unknown=true;}
        check(unknown&&JsonSerializer.Serialize(bindings)==before,"unknown action cannot change saved bindings");
        ModernCameraKeyboard(check);
        LinuxKeyMapping(check);
        ModernCameraEnvironment(check);
    }

    // Modern camera: movement keys drive the left stick (camera-relative) instead of the D-pad.
    static void LinuxKeyMapping(Action<bool,string> check) {
        // The native Linux game reads raylib/GLFW key codes; every default binding must translate.
        check(InputMapping.KeyboardDefaults().Values.All(key=>PlatformRuntime.LinuxKey(key)>0),"every default key has a Linux key code");
        check(PlatformRuntime.LinuxKey('W')=='W'&&PlatformRuntime.LinuxKey('7')=='7',"Linux letters and digits keep their ASCII codes");
        check(PlatformRuntime.LinuxKey(13)==257&&PlatformRuntime.LinuxKey(8)==259&&PlatformRuntime.LinuxKey(32)==32,"Linux Enter, Backspace and Space use GLFW codes");
        check(PlatformRuntime.LinuxKey(38)==265&&PlatformRuntime.LinuxKey(40)==264&&PlatformRuntime.LinuxKey(37)==263&&PlatformRuntime.LinuxKey(39)==262,"Linux arrows use GLFW codes");
        check(PlatformRuntime.LinuxKey(0)==0&&PlatformRuntime.LinuxKey(112)==290&&PlatformRuntime.LinuxKey(105)==329,"Linux unbound, F1 and keypad keys translate");
        bool rejected=false;try{PlatformRuntime.LinuxKey(255);}catch(IOException){rejected=true;}
        check(rejected,"an unmapped key is refused before launch");
        // A Keyboard selection must not shut out a connected controller (the game reads both).
        var settings=new Settings{InputDeviceId="keyboard",RumbleEnabled=false};
        var controller=new Controller(_=>null);controller.Configure(settings);
        var start=new System.Diagnostics.ProcessStartInfo();
        PlatformRuntime.ConfigureLinux(start,settings,controller);
        check(start.Environment["REO_LINUX_INPUT_DEVICE"]=="auto","Linux keyboard selection still reads controllers");
        check(start.Environment["REO_LINUX_RUMBLE"]=="0","Linux game follows the launcher's rumble switch");
    }
    static void ModernCameraKeyboard(Action<bool,string> check) {
        var bindings=InputMapping.KeyboardDefaults();
        Pad Analog(params int[] keys)=>InputMapping.Keyboard(bindings,keys.Contains,analogMovement:true);
        check(Analog('W')==new Pad(LY:32767)&&Analog('S')==new Pad(LY:-32768),"modern camera W/S drive the left stick, not the D-pad");
        check(Analog('A')==new Pad(LX:-32768)&&Analog('D')==new Pad(LX:32767),"modern camera A/D drive the left stick, not the D-pad");
        check(Analog('W','D')==new Pad(LX:32767,LY:32767),"modern camera diagonals combine both axes");
        check(Analog('W','S')==new Pad()&&Analog('A','D')==new Pad(),"modern camera opposite keys cancel");
        check(Analog('W',38)==new Pad(LY:32767,RY:32767),"modern camera keeps arrow keys on the right stick");
        check(Analog(32,'2')==new Pad(0x1200),"modern camera leaves face and shoulder buttons unchanged");
        check(InputMapping.Keyboard(bindings,key=>key=='W')==new Pad(1),"without the modern camera W stays digital D-pad");
    }

    static void ModernCameraEnvironment(Action<bool,string> check) {
        check(ModernCamera.Environment(new ModernCameraOptions()).Count==0,"modern camera off sets no game environment");
        var env=ModernCamera.Environment(new ModernCameraOptions{Enabled=true});
        check(env["REO_NATIVE_ROOM_CAMERA"]=="1"&&env["REO_CAMERA_MOD"]=="tps"&&env["REO_CAMERA_MOUSE"]=="1"&&env["REO_CAMERA_VIEW"]=="third","modern camera selects the native camera, TPS, third person and mouse look");
        check(ModernCamera.Environment(new ModernCameraOptions{Enabled=true,View="first"})["REO_CAMERA_VIEW"]=="first"&&ModernCamera.Environment(new ModernCameraOptions{Enabled=true,View="sideways"})["REO_CAMERA_VIEW"]=="third","modern camera view is first or third person only");
        check(env["REO_CAMERA_TPS"]=="distance=170,side=45,mouse_sens=0.06,yaw_speed=4,pitch_speed=3,invert_y=0,crosshair=1,r3=0","modern camera default over-the-shoulder tuning, crosshair on, R3 recentres");
        var tuned=ModernCamera.Environment(new ModernCameraOptions{Enabled=true,MouseLook=false,MouseSensitivity=200,StickSpeed=50,InvertY=true,Distance=9999,Shoulder=-40,Crosshair=false});
        check(tuned["REO_CAMERA_MOUSE"]=="0"&&tuned["REO_CAMERA_TPS"]=="distance=600,side=-40,mouse_sens=0.12,yaw_speed=2,pitch_speed=1.5,invert_y=1,crosshair=0,r3=0,aim_side=-50","modern camera tuning is clamped and uses invariant decimals; an old negative offset becomes the left shoulder");
        check(ModernCamera.Environment(new ModernCameraOptions{Enabled=true,ShoulderSide="left"})["REO_CAMERA_TPS"]=="distance=170,side=-45,mouse_sens=0.06,yaw_speed=4,pitch_speed=3,invert_y=0,crosshair=1,r3=0,aim_side=-50","the left shoulder mirrors the normal and the aiming camera position");
        var saved=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(new Settings{ModernCamera=new(){Enabled=true,Distance=420}}))!;
        check(saved.ModernCamera.Enabled&&saved.ModernCamera.Distance==420,"modern camera settings round-trip through settings.json");
        var skip=IntroSkip.Environment("file1",true);
        check(skip["REO_SKIP_INTRO"]=="1"&&skip.Count==1&&IntroSkip.Environment("file2",true).Count==1,"start at the main menu skips the boot screens in the game, without fast-forwarding");
        check(IntroSkip.Environment("file1",false).Count==0&&JsonSerializer.Deserialize<Settings>("{}")!.SkipIntro,"skipping the intro is on by default and off sets nothing");
        check(JsonSerializer.Deserialize<Settings>("{}")!.ModernCamera is {Enabled:false,MouseLook:true,Crosshair:true,ShoulderSide:"right"},"older settings default to the original camera with mouse look ready");
        check(JsonSerializer.Deserialize<Settings>("{}")!.ModernCamera.Mode=="fixed","older settings default to the Fixed camera mode");
        check(JsonSerializer.Deserialize<Settings>("{\"ModernCamera\":{\"Enabled\":true,\"View\":\"first\"}}")!.ModernCamera.Mode=="first","settings from the on/off switch read as the matching camera mode");
        foreach (var mode in ModernCameraOptions.Modes) {
            var chosen=new ModernCameraOptions{Mode=mode};
            var back=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(new Settings{ModernCamera=chosen}))!.ModernCamera;
            check(back.Mode==mode && (ModernCamera.Environment(back).Count==0)==(mode=="fixed"),$"camera mode {mode} round-trips and sets the game environment");
        }
        check(!JsonSerializer.Serialize(new ModernCameraOptions()).Contains("\"Mode\""),"the camera mode is stored as Enabled and View only");
    }
}
