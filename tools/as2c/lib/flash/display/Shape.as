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

		override public function contentBox():Boolean
		{
			if (_graphics == null)
				return false;
			_graphics.holder = this; // (what is drawn from now on is told to this object: DisplayObject.shownLook)
			var b:Array = _graphics.boundsShared();
			if (b == null)
				return false;
			boxL = b[0];
			boxT = b[1];
			boxR = b[2];
			boxB = b[3];
			return true;
		}

		override public function solidRect():Array
		{
			return _graphics == null ? null : _graphics.solidRect();
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_graphics != null)
				sliced(_graphics).render(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT));
		}

		override protected function contentHitTest(lx:Number, ly:Number):Boolean
		{
			return _graphics != null && sliced(_graphics).hitTestLocal(lx, ly);
		}

		override public function pixelContent():Boolean
		{
			return _graphics != null && _graphics.hasPaths();
		}

		override public function contentDrawn(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			return _graphics != null && sliced(_graphics).trianglesOn(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT));
		}

		override public function contentPolygons(target:BitmapData, m:Matrix, ct:ColorTransform, most:int):Boolean
		{
			return _graphics != null && sliced(_graphics).polygonsOn(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT), most);
		}

		override public function contentRecordable(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			return _graphics != null && sliced(_graphics).recordableOn(target, DisplayObject.matrixToArr(m, DisplayObject._gM), DisplayObject.ctToArr(ct, DisplayObject._gCT));
		}

		override public function contentCacheKey():int
		{
			return _graphics != null ? sliced(_graphics).contentKey() : -1;
		}

		// vector drawing the code made is a picture while its Graphics stay the same (DisplayObject.sigOf):
		// a filtered Shape (a glow on a drawn panel) is then filtered once, not again every frame
		override public function sigOf(h:Number):Number
		{
			if (_graphics != null)
				h = (h * 0.97 + _graphics.lookId * 1.61803) * 0.97 + _graphics.contentKey() * 1.13 + 3.7;
			return sigBase(h);
		}
	}
}
