// flash.display.Shape written in AS3: a DisplayObject with a Graphics.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;

	public class Shape extends DisplayObject
	{
		private var _graphics:Graphics = new Graphics();

		public function Shape()
		{
			super();
		}

		public function get graphics():Graphics
		{
			return _graphics;
		}

		override public function contentRect():Array
		{
			return _graphics.bounds();
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			_graphics.render(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT));
		}

		override protected function contentHitTest(lx:Number, ly:Number):Boolean
		{
			return _graphics != null && _graphics.hitTestLocal(lx, ly);
		}

		override public function pixelContent():Boolean
		{
			return _graphics != null && _graphics.hasPaths();
		}

		override public function contentRecordable(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			return _graphics != null && _graphics.recordableOn(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT));
		}

		override public function contentCacheKey():int
		{
			return _graphics != null ? _graphics.contentKey() : -1;
		}
	}
}
