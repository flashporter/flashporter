package
{
	// 2026-12-16, found by reading the translator (no game showed it yet): Object's own methods on an object of a
	// class that declares none (every class inherits them). o.toString(), o.toLocaleString() and o.valueOf() went to
	// the run time by name, which found no such method: it printed "as3: no such method" and gave undefined. A bare
	// toString() was an undefined function, and super.toString() was left untranslated. Flash gives
	// "[object ClassName]" (the class the object really is), or the toString of the subclass; valueOf gives the
	// object itself.
	public class T_ObjectToString
	{
		public static function run():void
		{
			var o:T_ObjectToString = new T_ObjectToString();
			trace(o.toString());
			var p:OtsPlain = new OtsPlain();
			trace(p.toString(), p.toString() == String(p), p.toLocaleString(), p.valueOf() == p);
			var named:OtsPlain = new OtsNamed();
			trace(named.toString(), named.toLocaleString(), named.valueOf() == named);
			trace(new OtsNamed().describe(), new OtsPlain().bare());
			trace(new OtsStatic().toString());
			// Object.prototype.toLocaleString is the same function as Object.prototype.toString (avmplus
			// core/Object.as: prototype.toString = prototype.toLocaleString = function() { return _toString(this) };
			// Ruffle's Object.as: prototype.toLocaleString = prototype.toString): "[object Name]", not the class's
			// own toString
			var own:OtsOwn = new OtsOwn();
			trace(own.toLocaleString(), own.superLocale(), new OtsOwnSub().toLocaleString());
			var d:OtsDynamic = new OtsDynamic();
			// a dynamic class keeps the call by name, which finds a toString stored at run time (without one it is
			// still "no such method": the run time has no fallback for Object's methods yet)
			d.toString = function():String { return "stored"; };
			trace(d.toString());
			var none:OtsPlain = null;
			try {
				trace(none.toString());
			} catch (e:TypeError) {
				trace("TypeError", e.errorID);
			}
			try {
				trace(none.valueOf());
			} catch (e2:TypeError) {
				trace("TypeError", e2.errorID);
			}
		}
	}
}

class OtsPlain
{
	public function bare():String
	{
		return toString() + "!";
	}
}

class OtsNamed extends OtsPlain
{
	override public function bare():String
	{
		return "b";
	}

	public function toString():String
	{
		return "named";
	}

	public function describe():String
	{
		return "N:" + super.toString();
	}
}

class OtsOwn
{
	public function toString():String
	{
		return "own";
	}

	public function superLocale():String
	{
		return super.toLocaleString();
	}
}

class OtsOwnSub extends OtsOwn
{
	override public function toString():String
	{
		return "sub";
	}
}

class OtsStatic
{
	public static function toString():String
	{
		return "static";
	}
}

dynamic class OtsDynamic
{
}
