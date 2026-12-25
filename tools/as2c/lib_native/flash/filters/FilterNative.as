// Declarations only (tools/as2c/lib_native): the C work of the library's ColorMatrixFilter and
// DisplacementMapFilter (flash/filters.c FilterNative_*).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class FilterNative
	{
		public static function colorMatrix(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point, matrix:Array):void {}
		public static function displacement(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point,
			mapBitmap:BitmapData, mapPoint:Point, componentX:uint, componentY:uint, scaleX:Number, scaleY:Number,
			mode:String, color:uint, alpha:Number):void {}
		public static function blur(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point,
			blurX:Number, blurY:Number, quality:int):void {}
		public static function shadow(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point,
			color:uint, alpha:Number, blurX:Number, blurY:Number, strength:Number, quality:int,
			dx:Number, dy:Number, inner:Boolean, knockout:Boolean, hideObject:Boolean):void {}
		// a gradient glow or (bevel) a gradient bevel; place 0: inner, 1: outer, 2: full
		public static function gradient(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point,
			colors:Array, alphas:Array, ratios:Array, blurX:Number, blurY:Number, strength:Number, quality:int,
			dx:Number, dy:Number, bevel:Boolean, place:int, knockout:Boolean):void {}
	}
}
