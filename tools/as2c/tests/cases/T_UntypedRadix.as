// 2026-12-11: x.toString(16) on an untyped value dropped the radix and gave the decimal text (the
// translator took every untyped toString for String(x)). Found by T_DynBitmapData (a pixel read through an
// Array, while porting Naya's Quest).
package {
	public class T_UntypedRadix {
		public static function run():void {
			var values:Array = [255, 4294967295, -10, 2.5, "text"];
			trace(values[0].toString(16), values[0].toString(2), values[0].toString());
			trace(values[1].toString(16), values[2].toString(16));
			trace(values[3].toString(10), values[4].toString());
		}
	}
}
