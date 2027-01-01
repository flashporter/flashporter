package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.media.SoundTransform;

	public class Sprite extends DisplayObjectContainer
	{
		public var buttonMode:Boolean = false;
		override protected function tabByItself():Boolean { return buttonMode; }
		public var useHandCursor:Boolean = true;
		public var hitArea:Sprite;
		override internal function mouseArea():DisplayObject { return hitArea != null ? hitArea : super.mouseArea(); }
		// ADAPTATION: kept and given back, no sound of the object is made louder or softer by it
		private var _soundTransform:SoundTransform;
		public function get soundTransform():SoundTransform { return SoundTransform.copyOf(_soundTransform); }
		public function set soundTransform(value:SoundTransform):void { _soundTransform = SoundTransform.kept(value); }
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

		// vector drawing of the code is a picture while its Graphics stay the same (Graphics.contentKey)
		override public function sigOf(h:Number):Number
		{
			if (_graphics != null)
				h = (h * 0.97 + _graphics.lookId * 1.61803) * 0.97 + _graphics.contentKey() * 1.13 + 7.3;
			return super.sigOf(h);
		}

		override public function solidRect():Array
		{
			if (_graphics == null || !_graphics.hasPaths())
				return super.solidRect();
			return numChildren == 0 ? _graphics.solidRect() : null;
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

		override public function drawContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_graphics == null || !_graphics.hasPaths())
				return;
			super.drawContent(target, m, ct);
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

		// the Sprite that startDrag moves with the pointer (one at a time, as in Flash), where the pointer is from its
		// x/y in its parent, and the rectangle (in its parent) its x/y is kept in
		private static var _drag:Sprite;
		private static var _dragDX:Number = 0;
		private static var _dragDY:Number = 0;
		private static var _dragBounds:Rectangle;
		// where the drag put the sprite last: another x / y now is the game's own change, and the drag goes on from there
		// (Ruffle moves the sprite by the pointer's change, so it keeps such a change too; T_DragMoved)
		private static var _dragX:Number = 0;
		private static var _dragY:Number = 0;

		// ADAPTATION: Flash moves the dragged sprite as the pointer moves. Here it moves at startDrag and once a frame
		// (Stage.enterFrame, before the frame's scripts and events), where the pointer is then.
		public function startDrag(lockCenter:Boolean = false, bounds:Object = null):void
		{
			_drag = this;
			_dragBounds = bounds as Rectangle;
			_dragDX = 0;
			_dragDY = 0;
			var p:Point = _dragPointer();
			if (!lockCenter && p != null) {
				_dragDX = p.x - x;
				_dragDY = p.y - y;
			}
			_dragX = x;
			_dragY = y;
			followDrag();
		}

		// (Flash ends the drag whichever sprite it is called on)
		public function stopDrag():void
		{
			if (_drag != null)
				_drag._dropTarget = _drag.underDrag();
			_drag = null;
			_dragBounds = null;
		}

		private var _dropTarget:DisplayObject;

		// what the dragged sprite is over now, or was let go on: the topmost object under the pointer that is not in the sprite itself
		public function get dropTarget():DisplayObject
		{
			return _drag == this ? underDrag() : _dropTarget;
		}

		private function underDrag():DisplayObject
		{
			var top:Stage = nativeStage();
			if (top == null || DisplayObject.pointerX <= -10000 || DisplayObject.pointerY <= -10000)
				return null;
			var under:Array = top.getObjectsUnderPoint(new Point(DisplayObject.pointerX, DisplayObject.pointerY));
			for (var i:int = under.length - 1; i >= 0; i--) {
				var o:DisplayObject = under[i] as DisplayObject;
				if (o != this && !contains(o))
					return o;
			}
			return null;
		}

		// the pointer in the dragged sprite's parent, null when it is off the stage (a touch screen before its first touch)
		private function _dragPointer():Point
		{
			if (DisplayObject.pointerX <= -10000 || DisplayObject.pointerY <= -10000)
				return null;
			var p:Point = new Point(DisplayObject.pointerX, DisplayObject.pointerY);
			return _parent != null ? _parent.globalToLocal(p) : p;
		}

		public static function followDrag():void
		{
			var s:Sprite = _drag;
			if (s == null)
				return;
			DisplayObject.pointerRead = true;
			var p:Point = s._dragPointer();
			if (p == null)
				return;
			_dragDX -= s.x - _dragX;
			_dragDY -= s.y - _dragY;
			var nx:Number = p.x - _dragDX, ny:Number = p.y - _dragDY;
			var r:Rectangle = _dragBounds;
			if (r != null) {
				nx = Math.max(Math.min(r.left, r.right), Math.min(nx, Math.max(r.left, r.right)));
				ny = Math.max(Math.min(r.top, r.bottom), Math.min(ny, Math.max(r.top, r.bottom)));
			}
			if (s.x != nx)
				s.x = nx;
			if (s.y != ny)
				s.y = ny;
			_dragX = s.x;
			_dragY = s.y;
		}

		public function Sprite()
		{
			super();
			if (swfAttach != null)
				swfAttach(this);
		}
	}
}
