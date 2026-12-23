// Declarations only (tools/as2c/lib_native): the machine's cameras and microphone (flash/capture.c).
package flash.media
{
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public class NativeCapture
	{
		public static function cameras():int { return 0; } // the 3DS: 0 outside, 1 inside
		public static function hasMicrophone():Boolean { return false; }
		public static function nearest(w:int, h:int):int { return 0; } // a camera's size: width * 65536 + height
		public static function openCamera(which:int, w:int, h:int, fps:int):Boolean { return false; }
		public static function closeCamera():void {}
		public static function picture(into:BitmapData):Boolean { return false; } // false: no new one
		public static function openMicrophone(rate:int, gain:int):int { return 0; } // the real rate, 0: it does not start
		public static function closeMicrophone():void {}
		public static function setGain(gain:int):void {}
		public static function samples(into:ByteArray):int { return 0; } // at its end, 16 bits, low byte first: how many
		// for the tests: two cameras and a microphone that make pictures and samples up
		public static function test(on:Boolean):void {}
	}
}
