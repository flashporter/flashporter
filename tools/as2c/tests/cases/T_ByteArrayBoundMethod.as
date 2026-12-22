package
{
	import flash.utils.ByteArray;

	// Tests taking ByteArray methods as bound Function values (as Away3D AWD2Parser does).
	public class T_ByteArrayBoundMethod
	{
		public static function run():void
		{
			var b:ByteArray = new ByteArray();
			b.writeByte(42);
			b.writeShort(1234);
			b.writeFloat(2.5);
			b.position = 0;
			var rb:Function = b.readByte;
			var rs:Function = b.readShort;
			var rf:Function = b.readFloat;
			trace("bound:", rb(), rs(), rf());
		}
	}
}
