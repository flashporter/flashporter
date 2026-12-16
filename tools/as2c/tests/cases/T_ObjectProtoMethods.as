// Object.prototype's toString, toLocaleString, valueOf, isPrototypeOf and propertyIsEnumerable, inherited by every
// object and class that declares no own one (Ruffle's class_to_string, class_value_of and array_valueof tests)
package
{
	public class T_ObjectProtoMethods
	{
		public static function run():void
		{
			trace(ProtoPlain.toString(), ProtoPlain.valueOf() === ProtoPlain, ProtoPlain.toLocaleString());
			var p:ProtoPlain = new ProtoPlain();
			var o:* = p;
			trace(o.toString(), o.valueOf() === p, o.toLocaleString());
			var a:Array = ["a", "b"];
			var ua:* = a;
			trace(ua.valueOf(), ua.valueOf() === a, ua.toLocaleString(), a.valueOf() === a);
			p.extra = 1;
			trace(o.propertyIsEnumerable("extra"), o.propertyIsEnumerable("declared"), o.isPrototypeOf(p));
			var withOwn:* = new ProtoNamed();
			trace(withOwn.toString(), String(withOwn.valueOf()));
			var mixed:* = ["s", 2, null, p];
			trace(mixed.toLocaleString());
		}
	}
}

dynamic class ProtoPlain
{
	public var declared:int = 1;
}

class ProtoNamed
{
	public function toString():String
	{
		return "named";
	}
}
