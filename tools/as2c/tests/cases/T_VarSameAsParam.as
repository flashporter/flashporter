// `var x` in a function whose parameter is also x: the same variable in AS3 (ECMA-262 10.1.3), and the
// var's initializer writes to the parameter (Ruffle's avm2/date_parse has `function f(date) { var date = ... }`).
package
{
	public class T_VarSameAsParam
	{
		public static function run():void
		{
			trace(twice("a"));
			trace(typed(3));
			trace(keep(7));
			var local:Function = function(s:String):String {
				var s:String = s + "!";
				return s;
			};
			trace(local("hi"));
			function inner(d) {
				trace("before " + d);
				var d = d * 2;
				return d;
			}
			trace(inner(21));
			trace(new VarHolder().m(5));
		}

		private static function twice(v:*):* {
			var v = v + v;
			return v;
		}

		private static function typed(n:int):int {
			var n:int = n + 1;
			return n;
		}

		private static function keep(k:*):* {
			var k;
			return k;
		}
	}
}

class VarHolder
{
	public function m(x:Number):Number {
		var x:Number = x * 10;
		return x;
	}
}
