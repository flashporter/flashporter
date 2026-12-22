package
{
	import flash.display.Sprite;

	public class DynAccessorCar extends Sprite
	{
		public var log:String = "";
		protected var _x:Number = 0;
		protected var _y:Number = 0;

		override public function set x(v:Number):void
		{
			log += "x" + v + ".";
			_x = v;
		}

		override public function get x():Number
		{
			return _x;
		}

		override public function set y(v:Number):void
		{
			log += "y" + v + ".";
			_y = v;
		}

		override public function get y():Number
		{
			return _y;
		}
	}
}
