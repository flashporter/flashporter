package
{
	// writeObject on a class of the program that extends ByteArray: its objectEncoding is AMF3 as a plain ByteArray's.
	// It stayed 0, so writeObject stopped with "AMF0 is not supported" (found 2026-12-16)
	public class T_BytesChildObject
	{
		public static function run():void
		{
			var b:BytesChild = new BytesChild();
			trace(b.objectEncoding, b.length, b.tag);
			b.writeObject({hp: 7, name: "x"});
			b.position = 0;
			var o:Object = b.readObject();
			trace(o.hp, o.name);
			// a 0 set by the program stays (AMF0: refused with an error), after a clear too
			b.objectEncoding = 0;
			b.clear();
			trace(b.objectEncoding);
		}
	}
}
