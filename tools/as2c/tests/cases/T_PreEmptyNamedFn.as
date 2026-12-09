package
{
	// an empty statement (a lone ;) and a named function expression that calls itself by its inner
	// name: the parser makes an Empty and a SelfFunction node for them (coverage.py)
	public class T_PreEmptyNamedFn
	{
		public static function run():void
		{
			;;
			var factorial:Function = function g(n:int):int
			{
				return n <= 1 ? 1 : n * g(n - 1);
			};
			trace(factorial(4));
		}
	}
}
