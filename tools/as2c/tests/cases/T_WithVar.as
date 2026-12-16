package
{
	// `var x = v` in a with body, where x is a member of the with object: the variable belongs to the function, but
	// the value is written to the name as it is found there, the object's member (ECMA-262 12.2). It went to the local.
	public class T_WithVar
	{
		public static function run():void
		{
			var c:WithBox = new WithBox();
			with (c) {
				var count:int = 5, other:int = 9;
				trace(count, other);
			}
			trace(c.count, count, other);
		}
	}
}
