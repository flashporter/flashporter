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
		// flash/raster.c: the size of bd is in someone's bounds, so dispose() is a change of the display tree
		public static function measured(bd:BitmapData):void {}
		// a number that changes with every write to a field of a display object or a Graphics (as3/as3rt.h as3_displayStamp)
		public static function displayStamp():uint { return 0; }
		// the object whose number was written as displayStamp became `stamp`, one of the last shownKept(); null: anything may have changed
		public static function shownAt(stamp:uint):Object { return null; }
		public static function shownKept():uint { return 0; }
		// 0: anything may have changed, 1: the object's place, 2: its content, 3: an object that is gone
		public static function shownKind(stamp:uint):int { return 0; }
		public static function shownChildren(container:DisplayObject):void {} // its list of children changed
		// the outline of a container's content (flash/raster.c): lists of x, y, x, y, ..
		public static function pointsNew():Vector.<Number> { return null; }
		public static function pointsClear(points:Vector.<Number>):void {}
		public static function pointsAdd(to:Vector.<Number>, from:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void {}
		public static function pointsCorners(to:Vector.<Number>, l:Number, t:Number, r:Number, bo:Number, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void {}
		public static function pointsFew(points:Vector.<Number>):void {}
		public static function pointsBox(points:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):Boolean { return false; }
		public static function boxL():Number { return 0; }
		public static function boxT():Number { return 0; }
		public static function boxR():Number { return 0; }
		public static function boxB():Number { return 0; }
		// flash/bitmap_sheet.h: once memory has run out, a large picture without pixels gets none for a small drawing: it goes into
		// a part (its place in sheetX, sheetY, read at once), and sheetBack puts that back (false: it reached the part's edge, nothing changed)
		public static function sheets(target:BitmapData):Boolean { return false; }
		// flash/bitmap_sheet.h: the half as large picture that a very large one is kept as (null: it is not); smallDrawn: it was drawn into
		public static function smallOf(target:BitmapData):BitmapData { return null; }
		public static function smallDrawn(target:BitmapData):void {}
		public static function sheetPart(target:BitmapData, l:Number, t:Number, r:Number, b:Number):BitmapData { return null; }
		public static function sheetX():int { return 0; }
		public static function sheetY():int { return 0; }
		public static function sheetBack(target:BitmapData, part:BitmapData, x:int, y:int):Boolean { return false; }
		// one of several parts of a drawing: it may go on beyond this one's edge
		public static function sheetStrip(target:BitmapData, part:BitmapData, x:int, y:int):Boolean { return false; }
		// flash/gpu.c Gpu_maskLayer: an empty picture on the GPU, at least w x h, for this frame; null: none (renderClipped)
		public static function maskLayer(target:BitmapData, w:int, h:int):BitmapData { return null; }
		// a layer whose picture has been used (its commands are recorded): free for the next mask in the same frame
		public static function maskDone(layer:BitmapData):void {}
		// flash/gpu.h Gpu_shownScale: how much smaller the screen shows the stage (1: as it is)
		public static function shownScale():Number { return 1; }
		// flash/gpu.c Gpu_filterLayer: a GPU surface for a filtered picture (renderFiltered's GPU path); null: none, draw on CPU
		public static function filterLayer(target:BitmapData, w:int, h:int):BitmapData { return null; }
		// scratch surfaces of a filter layer (up to two, by the filters' gpuScratch)
		public static function filterAttach(owner:BitmapData, s1:BitmapData, s2:BitmapData):Boolean { return false; }
		public static function filterDone(owner:BitmapData):void {}
		public static function filterStep(step:int):void {}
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
