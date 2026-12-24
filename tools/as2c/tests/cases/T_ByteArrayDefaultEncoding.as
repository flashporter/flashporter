package {
	import flash.net.ObjectEncoding;
	import flash.utils.ByteArray;

	/** 2026-12-24: ByteArray.defaultObjectEncoding was missing: what a program set was dropped. The values are OpenFL's
	 * test_defaultObjectEncoding (tests/utils/src/ByteArrayTest.hx, MIT), which its CI runs in Adobe AIR as well. */
	public class T_ByteArrayDefaultEncoding {
		public static function run():void {
			trace(ByteArray.defaultObjectEncoding, new ByteArray().objectEncoding);
			var before:ByteArray = new ByteArray();
			ByteArray.defaultObjectEncoding = ObjectEncoding.AMF0;
			trace(ByteArray.defaultObjectEncoding, new ByteArray().objectEncoding, before.objectEncoding);
			try {
				new ByteArray().writeObject({a: 1});
			} catch (e:Error) {
				trace(e.errorID); // ADAPTATION: AMF0 is not written here
			}
			ByteArray.defaultObjectEncoding = ObjectEncoding.AMF3;
			var b:ByteArray = new ByteArray();
			b.writeObject("x");
			trace(b.length, b.objectEncoding);
		}
	}
}
