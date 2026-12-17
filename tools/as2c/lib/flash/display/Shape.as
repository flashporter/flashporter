// flash.display.Shape written in AS3: a DisplayObject with a Graphics.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;

	public class Shape extends DisplayObject
	{
		private var _graphics:Graphics; // made when it is asked for: a timeline's pictures (SwfShape) never are

		public function Shape()
		{
			super();
		}

		public function get graphics():Graphics
		{
			if (_graphics == null)
				_graphics = new Graphics();
			return _graphics;
		}

		override public function contentRect():Array
		{
			return _graphics == null ? null : _graphics.bounds();
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_graphics != null)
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
