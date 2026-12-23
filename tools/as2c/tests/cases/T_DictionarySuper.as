package
{
	import flash.utils.Dictionary;

	// 2026-12-23, found by scanning 128 games (Run 3, Zombotron): a class built on Dictionary that gives super() its weakKeys
	// did not build ("the engine has no Dictionary_ctor")
	public class T_DictionarySuper
	{
		public static function run():void
		{
			var all:Array = [new Weak(), new Strong(), new Silent(), new Bare()];
			for each (var d:Dictionary in all) {
				var key:Object = {};
				d[key] = 5;
				d["a"] = "b";
				trace(d[key], d["a"], d is Dictionary);
			}
		}
	}
}

import flash.utils.Dictionary;

dynamic class Weak extends Dictionary
{
	public function Weak() { super(true); }
}

dynamic class Strong extends Dictionary
{
	public function Strong() { super(false); }
}

dynamic class Silent extends Dictionary
{
	public function Silent() { super(); }
}

dynamic class Bare extends Dictionary
{
}
