package
{
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.Sprite;
	import flash.filters.GlowFilter;
	import flash.geom.Matrix;

	// 2026-12-24: a filtered clip drawn into the program's own bitmap several times in one frame, each time another picture: its buffer
	// is a layer of its own size that is free again after it, not one of the frame's (Hack Slash Crawl, see DisplayObject.renderFiltered)
	public class T_FilterLoose
	{
		public static function run():void
		{
			var s:Sprite = new Sprite(), sheet:BitmapData = new BitmapData(200, 40, true, 0), one:BitmapData;
			s.filters = [new GlowFilter(0xFF0000, 1, 4, 4, 2, 1)];
			var same:Boolean = true;
			for (var i:int = 0; i < 5; i++)
			{
				s.graphics.clear();
				s.graphics.beginFill(0x0000FF);
				s.graphics.drawRect(0, 0, 10 + i, 12);
				s.graphics.endFill();
				sheet.draw(s, new Matrix(1, 0, 0, 1, 40 * i + 10, 10));
				// (the same alone, by a sprite that was never drawn: what it looks like is not changed)
				var fresh:Sprite = new Sprite();
				fresh.filters = s.filters;
				fresh.graphics.copyFrom(s.graphics);
				one = new BitmapData(40, 40, true, 0);
				one.draw(fresh, new Matrix(1, 0, 0, 1, 10, 10));
				for (var y:int = 0; y < 40; y++)
					for (var x:int = 0; x < 40; x++)
						same = same && one.getPixel32(x, y) == sheet.getPixel32(40 * i + x, y);
			}
			trace(same, sheet.getPixel32(15, 15).toString(16), sheet.getPixel32(9, 15) >>> 24 > 0);
			trace(DisplayObject.largestCut() > 0, DisplayObject.largestCut() < 40 * 40);
		}
	}
}
