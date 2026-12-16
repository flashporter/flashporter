// An Object literal with a valueOf function: Number(o), arithmetic and new Date(o) use what it gives, as in Flash
// (Ruffle's date test: new Date({valueOf: ...}))
package
{
	public class T_ObjectValueOf
	{
		public static function run():void
		{
			var o:Object = {valueOf: function():Number { return 929156400000; }};
			trace(Number(o), o * 1, o - 1, o > 9e11, new Date(o).time);
			var five:* = {valueOf: function():String { return "5"; }};
			trace(Number(five), five * 2);
			var notPrimitive:Object = {valueOf: function():Object { return {}; }};
			trace(Number(notPrimitive));
			var both:Object = {valueOf: function():int { return 3; }, toString: function():String { return "text"; }};
			trace(Number(both), String(both), both * both);
			var when:* = new Date(1000);
			trace(Number(when), when * 2, Number(new ValuedThing()), Number({}));
		}
	}
}

class ValuedThing
{
	public function valueOf():Number
	{
		return 42;
	}
}
