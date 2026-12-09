package
{
	// FFDec lost the object of a trace call and wrote `.trace(...)`: parse.py drops the dot
	// (trace is a global function), so the statement runs as trace.
	public class T_Ffdec
	{
		public static function run():void
		{
			.trace("dot dropped");
		}
	}
}
