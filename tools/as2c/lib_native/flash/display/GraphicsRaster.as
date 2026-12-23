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
		// a layer whose picture has been used (its commands are recorded): free for the next mask in the same frame
		public static function maskDone(layer:BitmapData):void {}
		// flash/gpu.c Gpu_filterLayer: a GPU surface for a filtered picture (renderFiltered's GPU path); null: none, draw on CPU
		public static function filterLayer(target:BitmapData, w:int, h:int):BitmapData { return null; }
		// scratch surfaces of a filter layer (up to two, by the filters' gpuScratch)
		public static function filterAttach(owner:BitmapData, s1:BitmapData, s2:BitmapData):Boolean { return false; }
		public static function filterDone(owner:BitmapData):void {}
		public static function filterFree(bd:BitmapData):void {}
		// keep a cached filter source picture on the CPU (flash/gpu.c Gpu_filterSource)
		public static function filterSource(bd:BitmapData):void {}
		// flash/raster.c GraphicsRaster_recordable: target is recorded for the GPU and the GPU draws this fill by
		// itself (an opaque colour or a gradient along one axis over one axis-aligned rectangle)
		public static function recordable(target:BitmapData, pts:Array, fill:Array, m:Array, ct:Array):Boolean { return false; }
		// flash/raster.c GraphicsRaster_triangles: every path is a triangle of a bitmap fill (a 3D scene) and the GPU has
		// taken them all; false: nothing is drawn
		public static function triangles(target:BitmapData, paths:Array, m:Array, ct:Array):Boolean { return false; }
		// flash/raster_polygons.h: every path, whatever its shape, as triangles for the GPU, at most `most` of them; false: nothing
		// is drawn
		public static function polygons(target:BitmapData, paths:Array, m:Array, ct:Array, most:int):Boolean { return false; }
		// flash/raster.c GraphicsRaster_face: a face of a 3D scene that has depth (flash.h Stereo_face): its shifts go behind the fill
		public static function face(fill:Array):void {}
	}
}
