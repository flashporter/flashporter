package
{
	// `v.length = n` on a Vector in an untyped variable: the new items have the element type's default, as with a
	// typed one. They were undefined, which a Vector never holds in Flash.
	public class T_DynamicVectorLength
	{
		public static function run():void
		{
			var v:* = new <int>[7];
			v.length = 3;
			trace(v.length, v[1], v[2] === 0);
			var n:* = new <Number>[1.5];
			n.length = 2;
			trace(n[1]);
			var b:* = new <Boolean>[true];
			b.length = 2;
			trace(b[1]);
			var s:* = new <String>["a"];
			s.length = 2;
			trace(s[1] === null);
			var a:* = [1];
			a.length = 2;
			trace(a[1] === undefined);
		}
	}
}
