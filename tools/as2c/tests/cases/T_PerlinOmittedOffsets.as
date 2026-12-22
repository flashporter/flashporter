// Omitting an optional Array parameter that maps to (const T *, uint32_t count) in C
// must pass NULL and 0 (Away3D FP11: BitmapData.perlinNoise with 8 arguments).
package {
	import flash.display.BitmapData;

	public class T_PerlinOmittedOffsets {
		public static function run():void {
			var bd:BitmapData = new BitmapData(8, 8, false, 0);
			bd.perlinNoise(4, 4, 2, 1, false, true, 7, true);
			trace(bd.width, bd.height, bd.getPixel(2, 2) >= 0);
			bd.dispose();
		}
	}
}
