package
{
	// 2026-12-22, Samorost 1 (Starling.juggler): a static getter and an instance getter of one name. Read from another
	// class, the static one was called by the instance one's C name (too few arguments: the C did not compile).
	// Flash: two members, one on the class and one on its objects.
	public class T_StaticTwinGetter
	{
		public static function run():void
		{
			trace(TwinGetterBox.size, new TwinGetterBox().size);
			TwinGetterBox.size = 7;
			trace(TwinGetterBox.size, TwinGetterBox.current.size);
			TwinGetterBox.current.size = 3;
			TwinGetterBox.size += 1;
			trace(TwinGetterBox.size, TwinGetterBox.current.size);
			var f:Function = TwinGetterBox.name;
			trace(f(), TwinGetterBox.name(), TwinGetterBox.current.name());
		}
	}
}

class TwinGetterBox
{
	public static var current:TwinGetterBox = new TwinGetterBox();
	private static var _shared:int = 1;
	private var _own:int = 2;

	public static function get size():int { return _shared; }
	public static function set size(v:int):void { _shared = v; }
	public function get size():int { return _own; }
	public function set size(v:int):void { _own = v; }
	public static function name():String { return "class"; }
	public function name():String { return "object"; }
}
