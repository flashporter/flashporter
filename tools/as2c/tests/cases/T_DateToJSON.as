package
{
	// Date.toJSON was missing (2026-12-16, audit DATE_AUDIT D-07): JSON.stringify(new Date(0)) gave {} as for an
	// object with no fields. AS3 Date.toJSON returns toString(), so JSON writes the date's text as a string.
	public class T_DateToJSON
	{
		public static function run():void
		{
			var d:Date = new Date(0);
			trace(JSON.stringify(d));
			trace(JSON.stringify({when: d, n: 1}));
			trace(d.toJSON("when"), JSON.stringify([new Date(NaN)]));
			var u:* = d;
			trace(u.toJSON(""), JSON.stringify(d, function(k:String, v:*):* { return v is String ? "<" + v + ">" : v; }));
		}
	}
}
