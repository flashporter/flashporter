package {
	/** 2026-12-23, Demons vs Fairyland: two classes named List, and Flixel's FlxQuadTree.add(ObjectOrGroup, List:uint): the
	 * parameter was taken for a class (the C did not compile). A parameter, a variable and a field come before a class. */
	public class T_LocalNamedClass {
		public static function run():void {
			var t:T_LocalNamedClass = new T_LocalNamedClass();
			t.add(4);
			trace(t.kept, twice(5), local());
			trace(new CaseSame().name(), t.other(3));
		}

		private var kept:uint;

		private function add(CaseSame:uint):void {
			kept = CaseSame;
			if (CaseSame > 1)
				add(CaseSame - 1);
			kept += CaseSame;
		}

		private static function twice(CaseSame:int):int { return CaseSame * 2; }

		private static function local():String {
			var CaseSame:String = "text";
			var f:Function = function():String { return CaseSame + "!"; };
			return f();
		}

		// the class where nothing hides it, in the same class
		private function other(n:int):String {
			var c:Object = new CaseSame();
			return (c is CaseSame) + " " + n;
		}
	}
}
