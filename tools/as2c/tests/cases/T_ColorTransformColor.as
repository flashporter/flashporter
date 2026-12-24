package {
	import flash.geom.ColorTransform;

	/** 2026-12-24: ColorTransform.color cut every offset to 8 bits. The first value is OpenFL's test_color
	 * (tests/geom/src/ColorTransformTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. */
	public class T_ColorTransformColor {
		public static function run():void {
			trace(new ColorTransform(0.1, 0.55, 0.4, 1, -255, 5, 255, 0).color.toString(16));
			trace(new ColorTransform(1, 1, 1, 1, 18, 52, 86, 0).color.toString(16));
			trace(new ColorTransform(1, 1, 1, 1, 0, 0, -1, 0).color.toString(16));
			var c:ColorTransform = new ColorTransform();
			c.color = 0xABCDEF;
			trace(c.color.toString(16), c.redOffset, c.greenOffset, c.blueOffset, c.alphaOffset, c.redMultiplier, c.alphaMultiplier);
		}
	}
}
