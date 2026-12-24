package {
	import flash.display.BitmapData;
	import flash.display.Sprite;
	import flash.filters.BitmapFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;

	/** 2026-12-24: object.filters gave the object's own list, and a filter changed later showed at once. Flash gives and takes
	 * copies, and cacheAsBitmap reads true while there are filters: OpenFL's test_filters and test_cacheAsBitmap
	 * (tests/displayobject/src/DisplayObjectTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. That a filter itself is copied when it is read is Adobe's reference. */
	public class T_FiltersCopied {
		// the colour of the glow beside the square, as it is drawn
		private static function glowOf(s:Sprite):String {
			var b:BitmapData = new BitmapData(30, 30, true, 0);
			b.draw(s);
			var c:uint = b.getPixel32(9, 15);
			return (c >>> 24) == 0 ? "none" : (c & 0xFF0000) != 0 ? "red" : "blue";
		}

		public static function run():void {
			var s:Sprite = new Sprite(), glow:GlowFilter = new GlowFilter(0xFF0000, 1, 4, 4);
			s.graphics.beginFill(0x00FF00);
			s.graphics.drawRect(10, 10, 10, 10);
			trace(s.filters.length, s.cacheAsBitmap);
			var list:Array = [glow];
			s.filters = list;
			trace(s.filters.length, s.filters[0] is GlowFilter, s.filters[0] == glow, s.cacheAsBitmap);
			s.filters.pop();
			list.push(new DropShadowFilter());
			trace(s.filters.length);
			glow.color = 0x0000FF;
			(s.filters[0] as GlowFilter).color = 0x0000FF;
			trace((s.filters[0] as GlowFilter).color.toString(16), glowOf(s));
			s.filters = [glow];
			trace((s.filters[0] as GlowFilter).color.toString(16), glowOf(s));
			s.filters = [];
			trace(s.filters.length, s.cacheAsBitmap, glowOf(s));
			s.cacheAsBitmap = true;
			s.filters = [glow];
			s.filters = null;
			trace(s.filters.length, s.cacheAsBitmap);
			s.cacheAsBitmap = false;
			trace(s.cacheAsBitmap);
			var any:* = s;
			any.filters = [new DropShadowFilter()];
			trace(any.filters.length, any.filters[0] is DropShadowFilter);
		}
	}
}
