package
{
	// a class named with FFDec's §...§ (a SWF's own name): keep_linked must find it as the
	// sanitized name and the C symbol must be valid (§0Lead§ -> _0Lead, not 0Lead).
	public class T_LinkName
	{
		public static function run():void
		{
			trace(§0Lead§.value);
		}
	}
}
