package
{
	// T_With's object: a field, a getter/setter pair and methods
	public class WithBox
	{
		public var count:int = 1;
		private var _label:String = "none";
		protected var tag:String = "box";

		public function get label():String
		{
			return _label;
		}

		public function set label(v:String):void
		{
			_label = v;
		}

		public function add(n:int):void
		{
			count += n;
		}

		public function twice():int
		{
			return count * 2;
		}
	}
}
