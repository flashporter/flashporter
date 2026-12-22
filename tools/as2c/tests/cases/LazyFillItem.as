package
{
	import flash.geom.Matrix;
	import flash.geom.Point;

	public class LazyFillItem
	{
		public var m:Matrix = new Matrix();
		public var at:Point = new Point();
		public var v:LazyFillVertex = new LazyFillVertex(0, 4);

		public function LazyFillItem()
		{
			super();
		}
	}
}
