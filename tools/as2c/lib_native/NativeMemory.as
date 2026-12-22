// Declarations only (tools/as2c/lib_native): ApplicationDomain.domainMemory and its operators (as3/bytes.c NativeMemory_*).
package
{
	import flash.utils.ByteArray;

	public class NativeMemory
	{
		public static function use(memory:ByteArray):void {}
		public static function li8(addr:int):int { return 0; }
		public static function li16(addr:int):int { return 0; }
		public static function li32(addr:int):int { return 0; }
		public static function lf32(addr:int):Number { return 0; }
		public static function lf64(addr:int):Number { return 0; }
		public static function si8(value:int, addr:int):void {}
		public static function si16(value:int, addr:int):void {}
		public static function si32(value:int, addr:int):void {}
		public static function sf32(value:Number, addr:int):void {}
		public static function sf64(value:Number, addr:int):void {}
	}
}
