package
{
	// The left operand sets a variable that the right one reads: AS3 reads it after the assignment. C does
	// not order the two operands of a binary operator, so the C read it before or after, by compiler and flags
	// (GCC with -fsanitize=shift read it before: T_Fuzz9 line 51). Built with that flag too (run_tests.py).
	public class T_OperandWriteRead
	{
		public static function run():void
		{
			var v:int = 5;
			var w:Number = 3;
			trace((v = 1) << v, (v = 2) + v, (v = 3) * v, (v = 4) - v);
			trace((w = 0.5) * w, (w = 8) / w, (w = 9) % w, (w = 2) > w, (w = 3) == w);
			var u:uint = 7;
			trace((u = 0) << (~u), (u = 1) | u << 3, (u = 5) & u);
			var i:int = 1;
			trace(i++ + i, ++i * i, i-- - i);
		}
	}
}
