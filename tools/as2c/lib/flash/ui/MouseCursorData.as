// flash.ui.MouseCursorData: a cursor's pictures and hot spot. The console shows no pointer
// (Mouse.as), so registerCursor keeps nothing; this is only the data holder the game fills.
package flash.ui
{
	import flash.display.BitmapData;
	import flash.geom.Point;

	public class MouseCursorData
	{
		public var data:Vector.<BitmapData>;
		public var hotSpot:Point;
		public var frameRate:Number = 0;
	}
}
