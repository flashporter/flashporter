package
{
	// The conversion functions and isNaN / isFinite / parseInt / parseFloat called with no argument
	// (CODE_REVIEW_TOOLS_C emit_calls.py:288): the translator read args[0] and crashed. AVM2 gives the
	// type's empty value (int() 0, String() ""), or the value of the parameter's default: isNaN(n:Number =
	// undefined) is true, parseInt(s:String = "NaN") is NaN.
	public class T_NoArgConv
	{
		public static function run():void
		{
			trace(int(), uint(), Number(), Boolean());
			trace("[" + String() + "]", String().length);
			trace(isNaN(), isFinite(), parseInt(), parseFloat());
			var i:int = int() + 1;
			var n:Number = Number() - 2.5;
			trace(i, n, uint() == 0, !Boolean());
		}
	}
}
