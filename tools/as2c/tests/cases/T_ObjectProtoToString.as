package {
	// Object.prototype's methods read as values and called with .call: Object.prototype.toString.call(e) is
	// "[object TypeError]" (Ruffle's avm2/constructprop_method prints errors this way). It read undefined
	public class T_ObjectProtoToString {
		public static function run():void {
			var ts:Function = Object.prototype.toString;
			trace(ts.call(new TypeError("x")), Object.prototype.toString.call(new Error()));
			trace(Object.prototype.toString.call({}), Object.prototype.toString.call([1, 2]));
			trace(Object.prototype.toString.call(new OptsOwn()), new OptsOwn().toString());
			trace(Object.prototype.toString.call("s"), Object.prototype.toString.call(OptsOwn));
			trace(Object.prototype.toLocaleString === Object.prototype.toString);
			var o:Object = {a: 1};
			trace(Object.prototype.hasOwnProperty.call(o, "a"), Object.prototype.hasOwnProperty.call(o, "b"));
			trace(Object.prototype.valueOf.call(o) == o);
			trace(o.toString(), String(o));
		}
	}
}

class OptsOwn {
	public function toString():String {
		return "own";
	}
}
