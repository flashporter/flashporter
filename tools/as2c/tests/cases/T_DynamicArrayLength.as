package
{
	// `a.length = n` on an Array or Vector held in an untyped variable (audit CODE_REVIEW_AS3_2026-12-08 M4): the
	// list grows or shrinks, as with a typed variable. The write went to a dynamic property named length, which a
	// read never saw, so `a.length = 0` did not empty the array.
	public class T_DynamicArrayLength
	{
		public static function run():void
		{
			var a:* = [1, 2, 3];
			a.length = 1;
			trace(a.length, a);
			a.length = 3;
			trace(a.length, a[2], 2 in a);
			a["length"] = 0;
			trace(a.length);
			var o:Object = [4, 5];
			o.length = 1;
			trace(o.length, o);
			var v:* = new Vector.<int>();
			v.push(7);
			v.push(8);
			v.length = 1;
			trace(v.length, v);
		}
	}
}
