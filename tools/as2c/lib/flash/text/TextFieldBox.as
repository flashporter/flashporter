// The background and border boxes of a TextField, drawn into a BitmapData. Moved out of TextField.as
// unchanged (audit SM1, 2026-12-16).
package flash.text
{
	import flash.display.BitmapData;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;

	public class TextFieldBox
	{
		// an axis-aligned box of the field (background, border) into the target
		public static function fill(target:BitmapData, m:Matrix, ct:ColorTransform, x:Number, y:Number, w:Number, h:Number, color:uint):void
		{
			var x0:Number = m.a * x + m.c * y + m.tx;
			var y0:Number = m.b * x + m.d * y + m.ty;
			var x1:Number = m.a * (x + w) + m.c * (y + h) + m.tx;
			var y1:Number = m.b * (x + w) + m.d * (y + h) + m.ty;
			var rm:Number = ct != null ? ct.redMultiplier : 1;
			var gm:Number = ct != null ? ct.greenMultiplier : 1;
			var bm:Number = ct != null ? ct.blueMultiplier : 1;
			var am:Number = ct != null ? ct.alphaMultiplier : 1;
			var ro:Number = ct != null ? ct.redOffset : 0;
			var go:Number = ct != null ? ct.greenOffset : 0;
			var bo:Number = ct != null ? ct.blueOffset : 0;
			var ao:Number = ct != null ? ct.alphaOffset : 0;
			var r:int = Math.max(0, Math.min(255, ((color >> 16) & 255) * rm + ro));
			var g:int = Math.max(0, Math.min(255, ((color >> 8) & 255) * gm + go));
			var b:int = Math.max(0, Math.min(255, (color & 255) * bm + bo));
			var a:int = Math.max(0, Math.min(255, 255 * am + ao));
			if (a == 0)
				return;
			var left:int = Math.round(Math.min(x0, x1));
			var top:int = Math.round(Math.min(y0, y1));
			var right:int = Math.round(Math.max(x0, x1));
			var bottom:int = Math.round(Math.max(y0, y1));
			var argb:uint = (uint(a) << 24) | (r << 16) | (g << 8) | b;
			if (a == 255) {
				target.fillRect(new Rectangle(left, top, right - left, bottom - top), argb);
				return;
			}
			for (var py:int = top; py < bottom; py++)
				for (var px:int = left; px < right; px++)
					target.setPixel32(px, py, blend(argb, target.getPixel32(px, py)));
		}

		private static function blend(src:uint, dst:uint):uint
		{
			var sa:Number = (src >>> 24) / 255;
			var da:Number = (dst >>> 24) / 255;
			var oa:Number = sa + da * (1 - sa);
			if (oa <= 0)
				return 0;
			var r:int = Math.round((((src >> 16) & 255) * sa + ((dst >> 16) & 255) * da * (1 - sa)) / oa);
			var g:int = Math.round((((src >> 8) & 255) * sa + ((dst >> 8) & 255) * da * (1 - sa)) / oa);
			var b:int = Math.round(((src & 255) * sa + (dst & 255) * da * (1 - sa)) / oa);
			return (uint(Math.round(oa * 255)) << 24) | (r << 16) | (g << 8) | b;
		}
	}
}
