package
{
	import flash.display.BitmapData;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// VIEWS (flash.h): a copyPixels of a part of a sheet over the whole of a bitmap without pixels copies
	// nothing; the bitmap looks at the sheet's pixels until it or the sheet is written (copy on write).
	// Flixel's calcFrame copies each sprite's frame from its sheet into _framePixels: pooled objects that
	// are never drawn held one each (Snailiad, 2026-11-22). The bitmap must still behave as a copy.
	public class T_BitmapView
	{
		public static function run():void
		{
			// a sheet of two 2x2 frames: red | green, with one blue pixel in the green one
			var sheet:BitmapData = new BitmapData(4, 2, true, 0xFFFF0000);
			sheet.fillRect(new Rectangle(2, 0, 2, 2), 0xFF00FF00);
			sheet.setPixel32(3, 1, 0xFF0000FF);
			var frame:BitmapData = new BitmapData(2, 2, true, 0);
			frame.copyPixels(sheet, new Rectangle(2, 0, 2, 2), new Point());
			trace(frame.getPixel32(0, 0).toString(16), frame.getPixel32(1, 1).toString(16));
			// the sheet written afterwards: the frame keeps what was copied
			sheet.fillRect(sheet.rect, 0xFF000000);
			trace(frame.getPixel32(0, 0).toString(16), frame.getPixel32(1, 1).toString(16), sheet.getPixel32(3, 1).toString(16));
			// the frame written: the sheet does not change
			var sheet2:BitmapData = new BitmapData(4, 2, true, 0xFF112233);
			sheet2.setPixel32(0, 0, 0xFF445566);
			var f2:BitmapData = new BitmapData(2, 2, true, 0);
			f2.copyPixels(sheet2, new Rectangle(0, 0, 2, 2), new Point());
			f2.setPixel32(0, 0, 0xFFFFFFFF);
			trace(f2.getPixel32(0, 0).toString(16), sheet2.getPixel32(0, 0).toString(16), f2.getPixel32(1, 1).toString(16));
			// a view of a view, then the first sheet changed: both keep their pixels
			var f3:BitmapData = new BitmapData(1, 1, true, 0);
			var f4:BitmapData = new BitmapData(2, 2, true, 0);
			f4.copyPixels(sheet2, new Rectangle(0, 0, 2, 2), new Point());
			f3.copyPixels(f4, new Rectangle(0, 0, 1, 1), new Point());
			sheet2.fillRect(sheet2.rect, 0);
			trace(f3.getPixel32(0, 0).toString(16), f4.getPixel32(0, 0).toString(16));
			// a tint after the copy (calcFrame with a colour), then the next frame copied again
			var sheet3:BitmapData = new BitmapData(4, 2, true, 0xFF808080);
			sheet3.fillRect(new Rectangle(2, 0, 2, 2), 0xFF404040);
			var f5:BitmapData = new BitmapData(2, 2, true, 0);
			f5.copyPixels(sheet3, new Rectangle(0, 0, 2, 2), new Point());
			f5.colorTransform(f5.rect, new ColorTransform(0.5, 1, 1, 1));
			trace(f5.getPixel32(0, 0).toString(16));
			f5.copyPixels(sheet3, new Rectangle(2, 0, 2, 2), new Point());
			trace(f5.getPixel32(0, 0).toString(16));
			// drawn into another bitmap, cloned, and drawn with a matrix
			var dst:BitmapData = new BitmapData(4, 4, true, 0);
			dst.copyPixels(f5, f5.rect, new Point(1, 1));
			trace(dst.getPixel32(0, 0), dst.getPixel32(1, 1).toString(16), dst.getPixel32(2, 2).toString(16));
			var c:BitmapData = f5.clone();
			trace(c.getPixel32(1, 0).toString(16));
			var dst2:BitmapData = new BitmapData(4, 4, true, 0);
			dst2.draw(f5, new Matrix(1, 0, 0, 1, 2, 2));
			trace(dst2.getPixel32(3, 3).toString(16), dst2.getPixel32(1, 1));
			// an opaque frame from a transparent sheet is a real copy, not a view
			var tsheet:BitmapData = new BitmapData(2, 2, true, 0xFFFF0000);
			var opaque:BitmapData = new BitmapData(2, 2, false, 0);
			opaque.copyPixels(tsheet, tsheet.rect, new Point());
			trace(opaque.getPixel32(0, 0).toString(16));
			// the sheet disposed: the frame keeps its pixels
			var sheet4:BitmapData = new BitmapData(2, 2, true, 0xFFABCDEF);
			sheet4.setPixel32(1, 1, 0xFF010203);
			var f6:BitmapData = new BitmapData(2, 2, true, 0);
			f6.copyPixels(sheet4, sheet4.rect, new Point());
			sheet4.dispose();
			trace(f6.getPixel32(1, 1).toString(16), f6.getPixel32(0, 0).toString(16));
			// Flash's bitmap size limit: a huge one is an ArgumentError, not an overflow
			try {
				new BitmapData(100000, 100000);
				trace("no limit");
			} catch (e:Error) {
				trace("too large", e.errorID);
			}
		}
	}
}
