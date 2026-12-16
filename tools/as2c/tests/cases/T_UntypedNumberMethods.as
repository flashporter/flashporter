package
{
	// toExponential / toPrecision / toLocaleString of a Number in an untyped variable: the run-time call gave
	// undefined (the branch for them stood behind the one that ends every Number call; found 2026-12-16)
	public class T_UntypedNumberMethods
	{
		public static function run():void
		{
			var n:* = 1234.5678;
			trace(n.toPrecision(6), n.toExponential(2), n.toFixed(1), n.toLocaleString());
			trace(n.toPrecision(undefined), n.toPrecision(null));
			try {
				n.toPrecision(30);
				trace("no error");
			} catch (e:RangeError) {
				trace(e.errorID);
			}
			trace(n.valueOf() == 1234.5678, (255 as Object).toString(16));
		}
	}
}
