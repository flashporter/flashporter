// The top-level JSON class (Flash Player 11): parse and stringify as ECMAScript 5 defines them.
// A syntax error: SyntaxError #1132 "Invalid JSON parse input."
package
{
	import flash.utils.describeType;
	import flash.utils.getQualifiedClassName;

	public final class JSON
	{
		public static function parse(text:String, reviver:Function = null):Object
		{
			var p:JSONParser = new JSONParser(text);
			var value:* = p.value();
			p.space();
			if (p.at < text.length)
				p.fail();
			if (reviver != null)
				return walk({"": value}, "", reviver);
			return value;
		}

		private static function walk(holder:Object, key:String, reviver:Function):*
		{
			var value:* = holder[key];
			if (value != null && typeof value == "object") {
				for (var k:String in value) {
					var v:* = walk(value, k, reviver);
					if (v === undefined)
						delete value[k];
					else
						value[k] = v;
				}
			}
			return reviver.call(holder, key, value);
		}

		public static function stringify(value:Object, replacer:* = null, space:* = null):String
		{
			var indent:String = "";
			if (space is Number) {
				for (var i:int = 0; i < Math.min(10, int(space)); i++)
					indent += " ";
			} else if (space is String)
				indent = String(space).substr(0, 10);
			var out:* = write(value, replacer is Function ? replacer : null, replacer is Array ? replacer : null, indent, "", {"": value}, "", []);
			return out === undefined ? null : out;
		}

		private static function quote(s:String):String
		{
			var out:String = "\"";
			for (var i:int = 0; i < s.length; i++) {
				var c:String = s.charAt(i);
				var n:int = s.charCodeAt(i);
				if (c == "\"")
					out += "\\\"";
				else if (c == "\\")
					out += "\\\\";
				else if (c == "\n")
					out += "\\n";
				else if (c == "\r")
					out += "\\r";
				else if (c == "\t")
					out += "\\t";
				else if (c == "\b")
					out += "\\b";
				else if (c == "\f")
					out += "\\f";
				else if (n < 0x20) {
					var h:String = n.toString(16);
					while (h.length < 4)
						h = "0" + h;
					out += "\\u" + h;
				} else
					out += c;
			}
			return out + "\"";
		}

		private static function write(value:*, fn:Function, keys:Array, indent:String, gap:String, holder:Object, key:String, seen:Array):*
		{
			if (value != null && typeof value == "object" && value.hasOwnProperty("toJSON") && value.toJSON is Function)
				value = value.toJSON(key);
			if (fn != null)
				value = fn.call(holder, key, value);
			if (value === null)
				return "null";
			if (value === undefined || value is Function)
				return undefined;
			if (value is Boolean)
				return value ? "true" : "false";
			if (value is Number)
				return isFinite(value) ? String(value) : "null";
			if (value is String)
				return quote(value);
			// an object inside itself: TypeError #1129 (it recursed until the stack overflowed: audit,
			// T_AuditLib)
			if (seen.indexOf(value) >= 0)
				throw new TypeError("Error #1129: Cyclic structure cannot be converted to JSON string.", 1129);
			seen.push(value);
			var text:* = writeObject(value, fn, keys, indent, gap, seen);
			seen.pop();
			return text;
		}

		private static function writeObject(value:*, fn:Function, keys:Array, indent:String, gap:String, seen:Array):*
		{
			var inner:String = gap + indent;
			var parts:Array = [];
			var i:int;
			if (value is Array) {
				for (i = 0; i < value.length; i++) {
					var item:* = write(value[i], fn, keys, indent, inner, value, String(i), seen);
					parts.push(item === undefined ? "null" : item);
				}
				if (parts.length == 0)
					return "[]";
				if (indent == "")
					return "[" + parts.join(",") + "]";
				return "[\n" + inner + parts.join(",\n" + inner) + "\n" + gap + "]";
			}
			var names:Array = keys;
			if (names == null) {
				names = [];
				// an object of a class: its public variables (the base class's first) and getters, then its dynamic
				// properties, as Flash writes them (Ruffle's json_stringify_order test; T_JsonClass). for-in alone
				// gives only the dynamic properties: a game's save object came out as {}
				var className:String = getQualifiedClassName(value);
				// Point and Rectangle have no reflection table here (they came out as {}): their variables, then their
				// getters (T_JsonPoint)
				if (className == "flash.geom::Point" || className == "Point")
					names = ["x", "y", "length"];
				else if (className == "flash.geom::Rectangle" || className == "Rectangle")
					names = ["x", "y", "width", "height", "left", "right", "top", "bottom", "topLeft", "bottomRight", "size"];
				else if (className != "Object") {
					var type:XML = describeType(value);
					for each (var f:XML in type.variable)
						names.push(String(f.@name));
					for each (var g:XML in type.accessor)
						names.push(String(g.@name));
				}
				for (var k:String in value)
					names.push(k);
			}
			for (i = 0; i < names.length; i++) {
				var v:* = write(value[names[i]], fn, keys, indent, inner, value, names[i], seen);
				if (v !== undefined)
					parts.push(quote(names[i]) + (indent == "" ? ":" : ": ") + v);
			}
			if (parts.length == 0)
				return "{}";
			if (indent == "")
				return "{" + parts.join(",") + "}";
			return "{\n" + inner + parts.join(",\n" + inner) + "\n" + gap + "}";
		}
	}
}

