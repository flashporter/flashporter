package
{
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.geom.Matrix;

	// beginBitmapFill(bitmap, matrix, repeat): repeat=false draws the bitmap once, the rest is transparent
	public class T_BitmapFill
	{
		public static function run():void
		{
			var tile:BitmapData = new BitmapData(2, 2, true, 0xFFFF0000);
			var canvas:BitmapData = new BitmapData(4, 4, true, 0x00000000);
			var shape:Shape = new Shape();
			shape.graphics.beginBitmapFill(tile, new Matrix(), false, false);
			shape.graphics.drawRect(0, 0, 4, 4);
			shape.graphics.endFill();
			canvas.draw(shape);
			var s:String = "";
			for (var y:int = 0; y < 4; y++)
				for (var x:int = 0; x < 4; x++)
					s += (canvas.getPixel32(x, y) >>> 24) > 0 ? "#" : ".";
			trace(s);
		}
	}
}
