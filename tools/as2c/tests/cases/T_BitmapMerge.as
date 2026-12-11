// 2026-12-11: BitmapData.merge did not exist ("no such method: BitmapData.merge"): Naya's Quest fades its
// screens and text boxes with it. Flash, per channel: (source * mult + dest * (256 - mult)) / 256 (the
// BitmapData.merge reference); an opaque target stays opaque.
package {
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class T_BitmapMerge {
		public static function run():void {
			var source:BitmapData = new BitmapData(4, 4, false, 0xC08000);
			var target:BitmapData = new BitmapData(4, 4, false, 0x204060);
			target.merge(source, new Rectangle(0, 0, 2, 2), new Point(1, 1), 0x80, 0x40, 0x100, 0);
			trace(target.getPixel32(1, 1).toString(16), target.getPixel32(2, 2).toString(16));
			trace(target.getPixel32(0, 0).toString(16), target.getPixel32(3, 3).toString(16));

			// cut at the target's edge, through an untyped value
			var targets:Array = [new BitmapData(4, 4, false, 0)];
			targets[0].merge(source, source.rect, new Point(2, 2), 0x100, 0x100, 0x100, 0x100);
			trace(targets[0].getPixel32(3, 3).toString(16), targets[0].getPixel32(1, 1).toString(16));

			// a transparent target merges its alpha too
			var clear:BitmapData = new BitmapData(2, 2, true, 0x40000000);
			var solid:BitmapData = new BitmapData(2, 2, true, 0xC0FFFFFF);
			clear.merge(solid, solid.rect, new Point(0, 0), 0x100, 0x100, 0x100, 0x80);
			trace((clear.getPixel32(0, 0) >>> 24).toString(16));
		}
	}
}
