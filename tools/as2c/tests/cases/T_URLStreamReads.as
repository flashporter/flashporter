// flash.net.URLStream's reads (2026-12-23): only readBytes, readUTFBytes, readUnsignedByte and readInt were there, a read
// without an open stream gave EOFError instead of IOError #2029, and PROGRESS and HTTP_STATUS were never sent.
package {
	import flash.display.Stage;
	import flash.errors.EOFError;
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.HTTPStatusEvent;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.net.URLRequest;
	import flash.net.URLStream;
	import flash.utils.ByteArray;
	import flash.utils.Endian;
	import flash.utils.getTimer;

	public class T_URLStreamReads {
		private static var stage:Stage = new Stage();
		private static var log:Array = [];

		private static function hear(e:Event):void {
			log.push(e.type);
			if (e is HTTPStatusEvent)
				log.push((e as HTTPStatusEvent).status);
		}

		private static function frame():void {
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
			trace(log.join(" "));
			log = [];
		}

		private static function error(f:Function):void {
			try {
				f();
				trace("no error");
			} catch (e:Error) {
				trace(e is IOError ? "IOError" : e is EOFError ? "EOFError" : "Error", e.errorID);
			}
		}

		public static function run():void {
			var s:URLStream = new URLStream();
			for each (var type:String in [Event.OPEN, Event.COMPLETE, ProgressEvent.PROGRESS, HTTPStatusEvent.HTTP_STATUS, IOErrorEvent.IO_ERROR])
				s.addEventListener(type, hear);
			trace(s.connected, s.bytesAvailable, s.endian, s.objectEncoding, s.diskCacheEnabled);
			error(function():void { s.readByte(); });
			error(function():void { s.close(); });

			// a PNG: 89 50 4E 47 0D 0A 1A 0A, 00 00 00 0D "IHDR", width, height
			s.load(new URLRequest("pics/BOX.png"));
			trace(s.connected, s.bytesAvailable);
			frame();
			trace(s.connected, s.readByte(), s.readUTFBytes(3), s.readShort(), s.readUnsignedShort(), s.readUnsignedInt());
			trace(s.readMultiByte(4, "us-ascii"), s.readUnsignedInt() < 5000);
			var rest:ByteArray = new ByteArray();
			s.endian = Endian.LITTLE_ENDIAN;
			trace(s.readShort() == 0, s.readBoolean());
			s.readBytes(rest);
			trace(rest.length > 20, s.bytesAvailable);
			error(function():void { s.readDouble(); });
			s.close();
			trace(s.connected, s.bytesAvailable);
			error(function():void { s.readFloat(); });

			s.load(new URLRequest("http://www.example.com/a.bin"));
			frame();
			trace(s.connected);
		}
	}
}
