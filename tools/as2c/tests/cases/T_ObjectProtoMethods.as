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
			// Object's toLocaleString is Object's toString, not the class's own (avmplus Object.as); an item whose
			// toLocaleString gives null adds "null" (avmplus Array.as: out += x.toLocaleString()), it crashed
			var withNull:* = [new ProtoNullLocale(), 1];
			trace(withOwn.toLocaleString(), withNull.toLocaleString());
			// an Array's items are enumerable, its length is not (avmplus ArrayObject::getAtomPropertyIsEnumerable)
			var arr:* = [1, 2];
			arr.foo = 3;
			trace(arr.propertyIsEnumerable(0), arr.propertyIsEnumerable("1"), arr.propertyIsEnumerable(2),
				arr.propertyIsEnumerable("length"), arr.propertyIsEnumerable("foo"));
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

class ProtoNullLocale
{
	public function toLocaleString():String
	{
		return null;
	}
}
