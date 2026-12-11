// 2026-12-11: a stroke was written pixel by pixel (setPixel32), which the GPU cannot record: Naya's Quest
// draws its background grid with Shapes into the 320x240 canvas every frame, so the canvas stayed on the
// CPU (11 fps on the 3DS). Opaque strokes are now written as runs with fillRect. This test holds the pixels
// of the strokes: the expected lines are the ones from before that change.
package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.geom.Matrix;

	public class T_StrokePixels {
		private static function line(target:BitmapData, thickness:Number, color:uint, alpha:Number, x0:int, y0:int, x1:int, y1:int):void {
			var s:Shape = new Shape();
			s.graphics.lineStyle(thickness, color, alpha);
			s.graphics.lineTo(x1 - x0, y1 - y0);
			var m:Matrix = new Matrix();
			m.translate(x0, y0);
			target.draw(s, m);
		}

		private static function show(b:BitmapData):void {
			for (var y:int = 0; y < b.height; y++) {
				var row:String = "";
				for (var x:int = 0; x < b.width; x++) {
					var p:uint = b.getPixel(x, y);
					row += p == 0 ? "." : p == 0xFF0000 ? "r" : p == 0x00FF00 ? "g" : p == 0x0000FF ? "b" : "+";
				}
				trace(row);
			}
		}

		public static function run():void {
			var b:BitmapData = new BitmapData(24, 12, false, 0);
			line(b, 1, 0xFF0000, 1, 1, 1, 20, 1);
			line(b, 1, 0x00FF00, 1, 2, 2, 2, 10);
			line(b, 1, 0x0000FF, 1, 4, 3, 22, 8);
			line(b, 1, 0xFF0000, 1, 20, 3, 15, 11);
			line(b, 3, 0x00FF00, 1, 6, 8, 12, 10);
			line(b, 1, 0xFF0000, 0.5, 4, 5, 10, 5);
			line(b, 1, 0x0000FF, 1, -5, 11, 30, 11);
			show(b);
		}
	}
}
