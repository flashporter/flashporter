// Declarations only (tools/as2c/lib_native): C functions of the engine that the AS3 library calls.
// Loaded like the engine's Flixel declarations: a call TextRender.advance(...) becomes
// TextRender_advance(...) from flash/text.h. Not a Flash class.
package flash.text
{
	import flash.display.BitmapData;

	public class TextRender
	{
		public static function advance(font:String, size:int, code:int):int { return 0; }
		public static function advanceText(font:String, size:int, text:String):int { return 0; }
		public static function ascent(font:String, size:int):int { return 0; }
		public static function descent(font:String, size:int):int { return 0; }
		public static function lineHeight(font:String, size:int):Number { return 0; }
		public static function drawText(target:BitmapData, font:String, size:int, text:String, x:Number, y:Number, color:uint,
			a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number,
			redMul:Number, greenMul:Number, blueMul:Number, alphaMul:Number,
			redOff:Number, greenOff:Number, blueOff:Number, alphaOff:Number):void {}
	}
}
