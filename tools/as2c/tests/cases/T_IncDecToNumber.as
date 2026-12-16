// ++ and -- turn the old value into a Number first; they never join strings like += does.
// The String cases come from SWFRecomp-CC's avm2_typed_value_ops regression test
// (ruffle-tests/tests/swfs/regression, MIT, (c) 2024 LittleCube, (c) 2025-2026 PeerInfinity).
package
{
	public class T_IncDecToNumber
	{
		public static function run():void
		{
			var s:* = "5";
			s++;
			trace("s " + s + " " + (typeof s));
			var p:* = "5";
			trace("post " + (p++) + " " + p);
			var q:* = "5";
			trace("pre " + (++q) + " " + (typeof q));
			var d:* = "5";
			d--;
			trace("dec " + d);
			var o:Object = {v: "10"};
			o.v++;
			trace("prop " + o.v + " " + (typeof o.v));
			o.missing++;
			trace("missing " + o.missing);
			var a:Array = ["1"];
			a[0]++;
			trace("index " + a[0] + " " + (typeof a[0]));
			var st:String = "7";
			st++;
			trace("string " + st + " " + (typeof st));
			var st2:String = "3";
			trace("string post " + (st2++) + " " + st2);
			var b:* = true;
			b++;
			trace("bool " + b);
			var n:* = null;
			n++;
			trace("null " + n);
			var u:* = undefined;
			u++;
			trace("undef " + u);
			var x:* = "abc";
			x--;
			trace("word " + x);
		}
	}
}
