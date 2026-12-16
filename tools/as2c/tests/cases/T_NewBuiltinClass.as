package
{
	import flash.utils.getDefinitionByName;

	// `new c()` on a Class value that holds a built-in class (audit CODE_REVIEW_AS3_2026-12-08 M1): the engine read
	// the class as an [Embed] file's path, so no Array, Object or String came back.
	public class T_NewBuiltinClass
	{
		public static function run():void
		{
			var c:Class = getDefinitionByName("Array") as Class;
			var a:* = new c();
			trace(a is Array, a.length);
			var c2:Class = Array;
			var b:* = new c2(3);
			trace(b is Array, b.length);
			var b2:* = new c2(1, 2);
			trace(b2.length, b2);
			var o:* = new (getDefinitionByName("Object") as Class)();
			o.x = 5;
			trace(typeof o, o.x);
			var s:Class = String;
			trace("[" + new s() + "]", "[" + new s(12) + "]");
			var n:Class = Number;
			trace(new n(), new n("2.5"));
			var i:Class = int;
			trace(new i(), new i(7.9));
			var bo:Class = Boolean;
			trace(new bo(), new bo(1));
		}
	}
}
