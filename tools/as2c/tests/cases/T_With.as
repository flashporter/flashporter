package
{
	import flash.geom.Point;

	// with (o) body (CODE_REVIEW_TOOLS_B parse.py:578, CONVERTER_GAPS G6): a name in the body that is a member
	// of o is o's member, before the function's own variables; o is evaluated once; with (null) is TypeError
	// #1009. Only an object of a known class (an untyped one is left as AS2C_TODO).
	public class T_With
	{
		private static var made:int = 0;

		public static function run():void
		{
			var p:Point = new Point(3, 4);
			var x:Number = 100; // a variable the with object hides
			with (p) {
				trace(length);
				x = 6;
				trace(x, y);
			}
			trace(p.x, x);
			var c:WithBox = new WithBox();
			with (c) {
				count += 2;
				add(3);
				label = "box";
				trace(count, label, twice());
			}
			trace(c.count, c.label);
			// nested: the inner object first, then the outer one
			var q:Point = new Point(7, 8);
			with (c)
				with (q)
					trace(x, count);
			// both have count: the inner one's
			var d:WithBox = new WithBox();
			d.count = 42;
			with (c)
				with (d)
					trace(count);
			// the object is evaluated once
			with (next()) {
				trace(count, count);
			}
			trace(made);
			var none:WithBox = null;
			try {
				with (none) {
					trace(count);
				}
			} catch (e:TypeError) {
				trace(e.errorID);
			}
			// a protected member of the object's class is not seen from another class: the name is the local
			var tag:String = "local";
			with (c) {
				trace(tag, count);
			}
		}

		private static function next():WithBox
		{
			made++;
			var b:WithBox = new WithBox();
			b.count = made * 10;
			return b;
		}
	}
}
