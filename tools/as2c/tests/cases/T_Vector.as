package
{
	// Vector.<T> keeps T: a store coerces (Vector.<int>.push(1.7) stores 1), new Vector.<T>(n) holds
	// n default values of T, a read is typed T. String(x) is the conversion function: "null" /
	// "undefined", while a store into a String keeps null.
	public class T_Vector
	{
		public static function run():void
		{
			var v:Vector.<int> = new Vector.<int>();
			v.push(1.7);
			v.push(-2.9, "12");
			v[3] = 4.5;
			trace(v, v.length, v[0] + v[1]);
			var z:Vector.<Number> = new Vector.<Number>(3);
			var f:Vector.<Boolean> = new Vector.<Boolean>(2);
			var s:Vector.<String> = new Vector.<String>(2);
			trace(z, f, s[0] == null, z[1] + 1);
			var lit:Vector.<uint> = new <uint>[1.5, -1];
			trace(lit, lit.pop(), lit.length);
			var us:Vector.<String> = new <String>["a"];
			us.unshift(3);
			trace(us, us[0] is String);
			var n:String = null;
			var u:* = undefined;
			var o:* = null;
			trace(String(n), String(u), String(o), String(n).length, String(3), String(true));
			var keep:String = n;
			trace(keep == null);
			var vv:Vector.<String> = new <String>["a"];
			var oo:Object = vv;
			var cc:Vector.<String> = oo as Vector.<String>;
			trace(cc != null, cc.length, cc[0]);
			var aa:Array = [1];
			trace(aa is Vector.<String>, (aa as Vector.<String>) == null, (null as Vector.<String>) == null);
		}
	}
}
