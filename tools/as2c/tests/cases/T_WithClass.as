package {
	// with on a class: its names are the class's static members, also in a function inside the body
	// (Ruffle's avm2/with). The generated C declared `Math *with_1` and did not compile
	public class T_WithClass {
		public static var count:int = 3;

		public static function twice(n:int):int {
			return n * 2;
		}

		public static function run():void {
			with (Math) {
				trace(abs(-10), floor(PI), max(2, 7));
			}
			with (Math) {
				var f:Function = function ():void {
					trace(floor(20.3));
				};
				f();
				var g:Function = function (abs:Number):Number {
					var floor:Number = 1;
					return abs + floor;
				};
				trace(g(5));
			}
			with (WcHelper) {
				trace(label, twice(4));
				label = "changed";
			}
			trace(WcHelper.label);
			with (T_WithClass) {
				count += 1;
				trace(count, twice(count));
			}
		}
	}
}

class WcHelper {
	public static var label:String = "helper";

	public static function twice(n:int):int {
		return n * 20;
	}
}
