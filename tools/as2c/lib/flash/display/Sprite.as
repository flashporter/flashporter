package flash.display
{
	public class Sprite extends DisplayObjectContainer
	{
		public var buttonMode:Boolean = false;
		public var useHandCursor:Boolean = true;
		public var hitArea:Sprite;
		public var soundTransform:Object;
		private var _graphics:Graphics;
		// set by the program's SwfSymbols (port.json "timeline"): makes the content of the symbol the object's
		// class is linked to. Null in a game without a timeline.
		public static var swfAttach:Function;

		public function get graphics():Graphics
		{
			if (_graphics == null)
				_graphics = new Graphics();
			return _graphics;
		}

		// vector drawing of the code is not known to stay: not a picture (DisplayObject.sigOf)
		override public function sigOf(h:Number):Number
		{
			if (_graphics != null) {
				sigBad = true;
				return h;
			}
			return super.sigOf(h);
		}

		override public function contentRect():Array
		{
			return _graphics == null ? null : _graphics.bounds();
		}

		override public function renderContent(target:BitmapData, m:Array, ct:Array):void
		{
			if (_graphics != null)
				_graphics.render(target, m, ct);
		}

		override protected function contentHitTest(lx:Number, ly:Number):Boolean
		{
			return _graphics != null && _graphics.hitTestLocal(lx, ly);
		}

		override public function pixelContent():Boolean
		{
			return _graphics != null && _graphics.hasPaths();
		}

		override public function contentRecordable(target:BitmapData, m:Array, ct:Array):Boolean
		{
			return _graphics != null && _graphics.recordableOn(target, m, ct);
		}

		override public function contentCacheKey():int
		{
			return _graphics != null ? _graphics.contentKey() : -1;
		}

		public function startDrag(lockCenter:Boolean = false, bounds:Object = null):void {}
		public function stopDrag():void {}

		public function Sprite()
		{
			super();
			if (swfAttach != null)
				swfAttach(this);
		}
	}
}
