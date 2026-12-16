package
{
	// An Array index is a whole number 0 .. 2^32-2 (as in Flash), for a number key and its text alike. The number
	// key went by 2^31-1 and the text key by 2^32-1. A typed Array cut a Number or uint key to an int, so
	// a[3000000000] = v was stored nowhere and a[-1] = v was dropped. An item from 2^27 on is kept by its name,
	// not as billions of empty places, and the length counts it. The maintainer's cases (2026-12-16) first; their
	// expected values follow the AS3 rules and were not checked in a Flash Player.
	public class T_ArrayBigIndex
	{
		public static function run():void
		{
			var a:Array = [];
			a[3000000000] = "big";
			trace(a.length, a[3000000000]);
			var b:Array = [];
			b["3000000000"] = "big";
			trace(b.length, b[3000000000], b["3000000000"]);
			var c:Array = [];
			c["-1"] = "m";
			trace(c[-1], c.length);
			// the same untyped, and with keys held in variables
			var u:* = [10, 20];
			u[3000000000] = "x";
			u["2147483647"] = "y";
			u[-1] = "n";
			trace(u.length, u[3000000000], u[2147483647], u["-1"]);
			var n:Number = 3000000000;
			var k:uint = 4294967294;
			var d:Array = [1];
			d[n] = "n";
			d[k] = "k";
			trace(d.length, d[n], d[3000000000], d[k], d["4294967294"]);
			// 2^32-1 is no index: a property, the length stays
			var e:Array = [];
			e[4294967295] = "p";
			trace(e.length, e[4294967295]);
			// in, hasOwnProperty, delete and a shorter length
			trace("3000000000" in a, 3000000000 in a, a.hasOwnProperty("3000000000"), "2147483647" in u, "1" in u, "2" in u);
			delete a[3000000000];
			trace(a.length, a[3000000000], "3000000000" in a);
			d.length = 3000000000;
			trace(d.length, d[n], d[k], d[0]);
			d.length = 1;
			trace(d.length, d[n], d[0]);
			// a fraction is a name too, and an int key is still a place
			var f:Array = [1, 2, 3];
			var h:Number = 1.5;
			f[h] = "half";
			var i:int = -2;
			f[i] = "minus";
			trace(f.length, f[1], f[h], f["1.5"], f[-2], f[2]);
		}
	}
}
