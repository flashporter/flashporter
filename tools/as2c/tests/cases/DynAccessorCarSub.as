package
{
	public class DynAccessorCarSub extends DynAccessorCar
	{
		public var wheels:int = 4;

		// (only the setter here: the getter is the one of the class above)
		override public function set x(v:Number):void
		{
			super.x = v * 10;
		}
	}
}
