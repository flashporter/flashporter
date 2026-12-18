// 2026-12-18: `this` in a static initializer or a static method is the class itself. mx.core.EdgeMetrics
// (Flex, in several Ruffle test SWFs) has `public static const EMPTY:EdgeMetrics = new this(0, 0, 0, 0)`,
// which became `as3_newv(self, ...)` and did not compile (`self` undeclared).
package {
	public class T_StaticThis {
		public static const EMPTY:T_StaticThis = new this(1, 2);
		public static var made:int = 0;

		public var a:int;
		public var b:int;

		public function T_StaticThis(a:int, b:int) {
			this.a = a;
			this.b = b;
			made++;
		}

		public static function make(n:int):T_StaticThis {
			return new this(n, n * 2);
		}

		public static function whoAmI():Boolean {
			return this == T_StaticThis;
		}

		public static function run():void {
			trace(EMPTY.a, EMPTY.b);
			var c:T_StaticThis = make(5);
			trace(c.a, c.b, made);
			trace(whoAmI());
		}
	}
}
