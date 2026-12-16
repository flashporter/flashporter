package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// a class that extends Array and calls super(args). The call was dropped, arguments and all, so
	// new AS_Len(5).length was 0. Flash builds the array as new Array(args) would: one number is a length
	// (RangeError #1005 if it is not a whole number >= 0), anything else the items.
	public class T_ArraySuperArgs
	{
		public static function run():void
		{
			var l:AS_Len = new AS_Len(5);
			trace(l.length, l[0]);
			l.push("x");
			trace(l.length, l[5]);
			var a:AS_Arr = new AS_Arr("p", "q", "r");
			trace(a.length, a.join("-"));
			var one:AS_Arr = new AS_Arr("only");
			trace(one.length, one[0]);
			var three:AS_Arr = new AS_Arr(3);
			trace(three.length, 0 in three, 0 in l, 5 in l);
			try
			{
				new AS_Arr(1.5);
				trace("no error");
			}
			catch (e:RangeError)
			{
				trace("RangeError", e.errorID);
			}
			try
			{
				new AS_Len(-1);
				trace("no error");
			}
			catch (e:RangeError)
			{
				trace("RangeError", e.errorID);
			}
		}
	}
}
