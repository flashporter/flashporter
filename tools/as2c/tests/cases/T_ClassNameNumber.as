// getQualifiedClassName of a Number: "int" only for a whole number that fits Flash's 29-bit int
// (Ruffle's int_edge_cases test); -0, NaN, the infinities and larger whole numbers are "Number"
package
{
	import flash.utils.getQualifiedClassName;

	public class T_ClassNameNumber
	{
		public static function run():void
		{
			var big:Number = 268435455;
			trace(getQualifiedClassName(big), getQualifiedClassName(big + 1), getQualifiedClassName(-big - 1), getQualifiedClassName(-big - 2));
			var zero:Number = 0;
			trace(getQualifiedClassName(zero), getQualifiedClassName(-zero), getQualifiedClassName(1.5));
			trace(getQualifiedClassName(Infinity), getQualifiedClassName(-Infinity), getQualifiedClassName(NaN));
			var u:uint = 4000000000;
			trace(getQualifiedClassName(u), getQualifiedClassName(7 as uint));
		}
	}
}
