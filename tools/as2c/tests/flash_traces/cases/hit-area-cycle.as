package
{
	import flash.display.Shape;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.events.Event;
	import flash.geom.Point;

	// A hitArea or a hit test state that holds its own sprite or button, and
	// two sprites that are each other's hitArea, as scripts see them in adl:
	// all of them set without an error, the hit tests a script asks ignoring
	// them, and the frames going on. (A button that is its own hit test state
	// is left out: adl stops playing with one on the stage.)
	public class HitAreaCycle extends Sprite
	{
		private var _frame:int = 0;
		private var _outer:Sprite;
		private var _inner:Sprite;
		private var _holder:Sprite;
		private var _button:SimpleButton;
		private var _a:Sprite;
		private var _b:Sprite;

		public function HitAreaCycle()
		{
			_outer = square(0, 0, 200);
			_inner = square(10, 10, 50);
			_outer.addChild(_inner);
			addChild(_outer);
			try
			{
				_inner.hitArea = _outer;
				trace("parent as hitArea", _inner.hitArea == _outer);
			}
			catch (e:Error)
			{
				trace("parent as hitArea threw", e.errorID);
			}

			try
			{
				_outer.hitArea = this;
				trace("root as hitArea", _outer.hitArea == this);
			}
			catch (e:Error)
			{
				trace("root as hitArea threw", e.errorID);
			}

			_holder = square(220, 0, 100);
			_button = new SimpleButton(box(30), box(30), box(30), box(30));
			_holder.addChild(_button);
			addChild(_holder);
			try
			{
				_button.hitTestState = _holder;
				trace("parent as hitTestState", _button.hitTestState == _holder, "kept in", _holder.parent == this);
			}
			catch (e:Error)
			{
				trace("parent as hitTestState threw", e.errorID);
			}

			_a = square(0, 220, 40);
			_b = square(60, 220, 40);
			addChild(_a);
			addChild(_b);
			_a.hitArea = _b;
			_b.hitArea = _a;
			trace("each other's", _a.hitArea == _b, _b.hitArea == _a);
			addEventListener(Event.ENTER_FRAME, enter);
		}

		private function enter(e:Event):void
		{
			_frame++;
			trace("frame", _frame);
			if (_frame != 1)
			{
				return;
			}

			// Once drawn: Flash's hit tests find nothing in the constructor.
			trace("inner.hitTestPoint", _inner.hitTestPoint(100, 100, true), _inner.hitTestPoint(20, 20, true));
			trace("button.hitTestPoint", _button.hitTestPoint(225, 5, true), _button.hitTestPoint(260, 60, true),
					_button.hitTestPoint(225, 5, false), _button.hitTestPoint(260, 60, false));
			trace("hitTestObject", _button.hitTestObject(_holder), _inner.hitTestObject(_outer), _a.hitTestObject(_b));
			trace("button bounds", _button.getBounds(this), "holder bounds", _holder.getBounds(this));
			trace("under", getObjectsUnderPoint(new Point(225, 5)).length, getObjectsUnderPoint(new Point(260, 60)).length);
			trace("a.hitTestPoint", _a.hitTestPoint(5, 225, true), _a.hitTestPoint(65, 225, true));
		}

		private function box(size:Number):Shape
		{
			const s:Shape = new Shape();
			s.graphics.beginFill(0x00cc00);
			s.graphics.drawRect(0, 0, size, size);
			return s;
		}

		private function square(x:Number, y:Number, size:Number):Sprite
		{
			const s:Sprite = new Sprite();
			s.graphics.beginFill(0x3366cc);
			s.graphics.drawRect(0, 0, size, size);
			s.x = x;
			s.y = y;
			return s;
		}
	}
}
