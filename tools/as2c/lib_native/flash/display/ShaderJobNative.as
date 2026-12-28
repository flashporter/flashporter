// Declarations only (tools/as2c/lib_native): the C functions of the Pixel Bender engine
// (flash/pbj.h) that flash.display.ShaderJob calls. Not a Flash class.
package flash.display
{
	import flash.utils.ByteArray;

	public class ShaderJobNative
	{
		public static function run(byteCode:ByteArray, shaderData:Object, target:Object, width:int, height:int):void { }
		public static function runFilter(byteCode:ByteArray, shaderData:Object, target:BitmapData, source:BitmapData, sx:int, sy:int, sw:int, sh:int, dx:int, dy:int):void { }
		public static function lastUsedAot():Boolean { return false; }
	}
}
