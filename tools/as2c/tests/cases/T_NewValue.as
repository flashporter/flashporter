package {
	// `new v()` where v has no known class: a function value is a constructor (a new Object is its `this`),
	// a method is TypeError #1064, any other value TypeError #1007. A Class value is still built
	public class T_NewValue {
		public function m():void {}

		private static function tryNew(label:String, v:*):void {
			try {
				var o:* = new v();
				trace(label + " ok " + typeof o);
			} catch (e:TypeError) {
				trace(label + " " + e.errorID);
			}
		}

		public static function run():void {
			var F:Function = function (a:int):void { this.x = a; };
			var o:* = new F(5);
			trace("fn " + o.x);
			var G:* = function ():Object { return {y: 2}; };
			trace("result " + new G().y);
			var c:* = Array;
			trace("class " + new c(3).length);
			var t:T_NewValue = new T_NewValue();
			tryNew("method", t.m);
			tryNew("number", 99);
			tryNew("null", null);
			tryNew("undefined", undefined);
			tryNew("object", {});
		}
	}
}
