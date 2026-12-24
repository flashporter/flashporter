// The matrix a rotation makes, in 65536ths: Flash reads its sine from a
// table of quarter degrees and goes a quarter of the way it should between
// two of them, so 33.1 degrees is off and 33 and 33.25 are not.
package
{
	import flash.display.Sprite;
	import flash.geom.Matrix;

	public class RotationTerms extends Sprite
	{

		public function RotationTerms()
		{
			var turned:Sprite = new Sprite();
			var angles:Array = [0, 0.1, 1, 10.1, 33, 33.1, 33.2, 33.25, 33.3, 45, 89.9, 90, 120.1, 179.95, 180, -33.1, -90, 270.3, 1000.7];
			for (var i:int = 0; i < angles.length; i++)
			{
				turned.rotation = angles[i];
				var m:Matrix = turned.transform.matrix;
				trace(angles[i], Math.round(m.a * 65536), Math.round(m.b * 65536), Math.round(m.c * 65536), Math.round(m.d * 65536));
			}

			turned.graphics.beginFill(0);
			turned.graphics.drawRect(0, 0, 1000, 10);
			turned.rotation = 33.1;
			trace(turned.width, turned.height);
		}
	}
}
