package
{
	// Regression test for uint.MAX_VALUE / Infinity arguments to String.substr,
	// substring, slice, indexOf, and lastIndexOf (Away3D ParserUtil.toString passes
	// uint.MAX_VALUE to substr, which previously wrapped to -1 in int32_t on ARM).
	public class T_StringUintMax
	{
		public static function run():void
		{
			var s:String = "hello world";
			var u:uint = uint.MAX_VALUE;
			trace(s.substr(0, uint.MAX_VALUE));
			trace(s.substr(0, u));
			trace(s.substr(6, u));
			trace(s.substr(0, Infinity));
			trace(s.substr(0, -1));
			trace(s.substr(NaN, u));
			trace(s.substring(0, u));
			trace(s.substring(u, 6));
			trace(s.substring(0, Infinity));
			trace(s.slice(0, u));
			trace(s.slice(-5, u));
			trace(s.slice(0, Infinity));
			trace(s.indexOf("o", 0), s.indexOf("o", u));
			trace(s.lastIndexOf("l", u), s.lastIndexOf("l", Infinity), s.lastIndexOf("l", NaN));
			var d:* = s;
			trace(d.substr(0, u), d.substring(6, u), d.slice(6, u));
			trace(d.indexOf("o", u), d.lastIndexOf("l", u));
		}
	}
}
