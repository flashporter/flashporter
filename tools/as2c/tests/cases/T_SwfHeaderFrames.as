// 2026-12-16: SwfHeader.frames, the SWF frame count that Loader.loadBytes gives the empty MovieClip of a SWF.
// It was Loader.swfFrames; Loader keeps that name and calls SwfHeader (audit SM4). FWS and CWS headers with
// a 1-byte RECT (0 bits per value) and 7 frames, a ZWS one, a short one and null.
package
{
	import flash.display.Loader;
	import flash.display.SwfHeader;
	import flash.utils.ByteArray;

	public class T_SwfHeaderFrames
	{
		private static function swf(sig:String, compress:Boolean):ByteArray
		{
			var body:ByteArray = new ByteArray();
			body.writeByte(0);    // RECT: 0 bits per value, 1 byte
			body.writeByte(0);    // frame rate (8.8)
			body.writeByte(24);
			body.writeByte(7);    // frame count, little endian
			body.writeByte(0);
			body.writeByte(0x40); // a ShowFrame tag would start here
			body.writeByte(0);
			if (compress)
				body.compress();
			var b:ByteArray = new ByteArray();
			b.writeUTFBytes(sig);
			b.writeByte(10);
			b.writeUnsignedInt(0);
			b.writeBytes(body);
			return b;
		}

		public static function run():void
		{
			trace(SwfHeader.frames(swf("FWS", false)), SwfHeader.frames(swf("CWS", true)), Loader.swfFrames(swf("FWS", false)));
			var short:ByteArray = new ByteArray();
			short.writeUTFBytes("FWS");
			trace(SwfHeader.frames(swf("ZWS", false)), SwfHeader.frames(short), SwfHeader.frames(null));
		}
	}
}
