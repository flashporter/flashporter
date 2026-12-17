package {
	// with (o) on an untyped object or an Object: a name that is nothing else in the code is o's property, read at
	// run time (Ruffle's avm2/json_stringify and avm2/try_catch). It was an untranslated place
	public class T_WithDynamic {
		public static function run():void {
			var parsed:* = JSON.parse('{"a": 1, "b": "two", "e": {"f": [3, 4]}}');
			with (parsed) {
				trace(a, b, e.f, e.f[1], typeof missing);
			}
			var o:Object = new Object();
			o["foo"] = 5;
			var local:String = "mine";
			with (o) {
				trace(typeof foo, foo + 1, local);
				foo = 9;
			}
			trace(o.foo);
			var count:int = 0;
			with ({x: 10, y: 20}) {
				count = x + y;
			}
			trace(count);
			var nothing:* = null;
			try {
				with (nothing) {
					trace("not here");
				}
			} catch (err:TypeError) {
				trace("TypeError", err.errorID);
			}
		}
	}
}
