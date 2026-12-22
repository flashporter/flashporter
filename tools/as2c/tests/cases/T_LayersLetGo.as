// DisplayObject.urgent: no memory at all. The pictures objects keep of themselves go when this frame has not drawn them,
// and are made again at the next draw, the same (Lume at 64 MB held 7 MB of them, 2026-12-22)
package
{
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.filters.GlowFilter;
	import flash.geom.Rectangle;

	public class T_LayersLetGo
	{
		private static function box(color:uint):Shape
		{
			var s:Shape = new Shape();
			s.graphics.beginFill(color);
			s.graphics.drawRect(4, 4, 20, 12);
			s.graphics.endFill();
			return s;
		}

		private static function drawn(o:DisplayObject):String
		{
			var bd:BitmapData = new BitmapData(40, 30, true, 0);
			var all:Sprite = new Sprite();
			all.addChild(o);
			bd.draw(all);
			var sum:uint = 0;
			for (var y:int = 0; y < 30; y++)
				for (var x:int = 0; x < 40; x++)
					sum = sum * 31 + bd.getPixel32(x, y);
			return sum.toString(16);
		}

		public static function run():void
		{
			var glow:Shape = box(0xFF0000);
			glow.filters = [new GlowFilter(0x00FF00, 1, 4, 4, 2, 1)];
			var cut:Shape = box(0x0000FF);
			cut.scrollRect = new Rectangle(6, 6, 10, 5);
			var masked:Shape = box(0x00FFFF);
			masked.mask = box(0);
			for each (var o:DisplayObject in [glow, cut, masked]) {
				DisplayObject.layersBegin();
				DisplayObject.urgent();
				var first:String = drawn(o);
				DisplayObject.urgent();
				var second:String = drawn(o); // drawn in this frame: still there
				DisplayObject.layersBegin();
				var some:Boolean = DisplayObject.urgent();
				trace(some, DisplayObject.urgent(), first == second, first == drawn(o), first != "0");
			}
		}
	}
}
