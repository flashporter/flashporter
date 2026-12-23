// flash.media.Camera and Microphone (2026-12-23): the classes were missing, though the console has both (cam:u, mic:u). Here with the
// made-up devices of flash/capture.c: every picture has one red more, green and blue are the place; the samples are a saw.
package {
	import flash.display.BitmapData;
	import flash.display.Stage;
	import flash.events.ActivityEvent;
	import flash.events.Event;
	import flash.events.SampleDataEvent;
	import flash.events.StatusEvent;
	import flash.geom.Rectangle;
	import flash.media.Camera;
	import flash.media.Microphone;
	import flash.media.NativeCapture;
	import flash.media.Video;
	import flash.utils.ByteArray;
	import flash.utils.getTimer;

	public class T_Camera {
		private static var stage:Stage = new Stage();

		private static function frame():void {
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
		}

		private static function seen(b:BitmapData, x:int, y:int):String {
			var c:uint = b.getPixel(x, y);
			return (c >> 8 & 255) + "," + (c & 255);
		}

		public static function run():void {
			trace(Camera.isSupported, Camera.names.length, Camera.getCamera(), Microphone.isSupported, Microphone.getMicrophone());
			NativeCapture.test(true);
			trace(Camera.isSupported, Camera.names, Microphone.names);

			var c:Camera = Camera.getCamera();
			trace(c.name, c.index, c.width, c.height, c.fps, c.muted, c == Camera.getCamera("0"), Camera.getCamera("1").name, Camera.getCamera("2"));
			for each (var size:Array in [[320, 240], [300, 200], [170, 125], [9999, 9999], [1, 1]]) {
				c.setMode(size[0], size[1], 60);
				trace(size, "->", c.width, c.height, c.fps);
			}
			c.addEventListener(StatusEvent.STATUS, function(e:StatusEvent):void { trace(e.code); });
			var pictures:int = 0;
			var count:Function = function(e:Event):void { pictures++; };

			// a Video of half its size
			var v:Video = new Video(80, 60);
			trace(v.width, v.height, v.videoWidth);
			v.x = 10;
			stage.addChild(v);
			v.attachCamera(c);
			frame();
			var out:BitmapData = new BitmapData(100, 60, false, 0);
			out.draw(stage);
			trace(v.videoWidth, v.videoHeight, seen(out, 10, 0), seen(out, 50, 30), seen(out, 5, 5));
			var red:int = out.getPixel(50, 30) >> 16;
			frame();
			out.draw(stage);
			trace("a new picture", (out.getPixel(50, 30) >> 16) - red);
			v.attachCamera(null);
			frame();
			red = out.getPixel(50, 30) >> 16;
			out.draw(stage);
			trace("the last one stays", (out.getPixel(50, 30) >> 16) - red);
			v.clear();
			trace(v.videoWidth);

			c.addEventListener(Event.VIDEO_FRAME, count);
			frame();
			frame();
			trace("pictures", pictures);
			c.removeEventListener(Event.VIDEO_FRAME, count);
			var bytes:ByteArray = new ByteArray();
			c.copyToByteArray(new Rectangle(3, 4, 2, 1), bytes);
			var list:Vector.<uint> = new Vector.<uint>();
			c.copyToVector(new Rectangle(3, 4, 2, 1), list);
			trace(bytes.length, bytes[2], bytes[3], bytes[7], list.length, list[1] & 0xFFFF);
			trace(c.activityLevel >= 0);

			var m:Microphone = Microphone.getMicrophone();
			trace(m.rate, m.gain, m.silenceLevel, m.silenceTimeout, m.activityLevel, m.muted);
			m.rate = 20;
			m.gain = 130;
			trace(m.rate, m.gain);
			m.rate = 8;
			m.addEventListener(StatusEvent.STATUS, function(e:StatusEvent):void { trace(e.code); });
			m.addEventListener(ActivityEvent.ACTIVITY, function(e:ActivityEvent):void { trace("activity", e.activating); });
			var heard:Function = function(e:SampleDataEvent):void {
				var high:Number = 0;
				trace("samples", e.position, e.data.bytesAvailable / 4);
				while (e.data.bytesAvailable > 0)
					high = Math.max(high, e.data.readFloat());
				trace(high.toFixed(2), m.activityLevel.toFixed(0));
			};
			m.addEventListener(SampleDataEvent.SAMPLE_DATA, heard);
			frame();
			frame();
			m.removeEventListener(SampleDataEvent.SAMPLE_DATA, heard);
			frame();
			trace("quiet");
			frame();
			NativeCapture.test(false);
		}
	}
}
