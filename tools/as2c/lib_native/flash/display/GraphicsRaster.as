// Declarations only (tools/as2c/lib_native): the polygon fill of flash.display.Graphics in C
// (flash/raster.c GraphicsRaster_fillPolygon): the same scan lines and colours as the AS3 it replaced.
package flash.display
{
	public class GraphicsRaster
	{
		public static function fillPolygon(target:BitmapData, pts:Array, fill:Array, m:Array, ct:Array):void {}
		// flash/raster.c GraphicsRaster_strokeLine: an opaque 1 px segment drawn from one repeating piece; false:
		// not taken (Graphics.strokeRuns draws it)
		public static function strokeLine(target:BitmapData, x0:int, y0:int, x1:int, y1:int, c:uint):Boolean { return false; }
		// flash/raster.c: a Bitmap shows bd (flash/gpu.c Gpu_stageBitmap: it may be the game's canvas)
		public static function stageBitmap(bd:BitmapData):void {}
		// flash/gpu.c Gpu_maskLayer: an empty picture on the GPU, at least w x h, for this frame; null: none (renderClipped)
		public static function maskLayer(target:BitmapData, w:int, h:int):BitmapData { return null; }
		// flash/raster.c GraphicsRaster_recordable: target is recorded for the GPU and the GPU draws this fill by
		// itself (an opaque colour or a gradient along one axis over one axis-aligned rectangle)
		public static function recordable(target:BitmapData, pts:Array, fill:Array, m:Array, ct:Array):Boolean { return false; }
	}
}
