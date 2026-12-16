// JSON.stringify of an object of a class: its public variables and getters, then its dynamic properties
// (Flash's order: Ruffle's json_stringify_order test); private, protected and static members and a setter
// alone are left out
package
{
	public class T_JsonClass
	{
		public static function run():void
		{
			var s:JsonStruct = new JsonStruct();
			s.d1 = 7;
			trace(JSON.stringify(s));
			var p:JsonPlayer = new JsonPlayer();
			trace(JSON.stringify({player: p}));
			var u:* = p;
			trace(JSON.stringify([u]));
			trace(JSON.stringify({a: 1, b: [true]}));
			trace(JSON.stringify(p, null, 1));
		}
	}
}

dynamic class JsonStruct
{
	public var s1:int = 1;
	public const s2:String = "x";
	private var hidden:int = 5;
	public static var st:int = 9;

	public function get m1():int
	{
		return 3;
	}

	public function set w(v:int):void
	{
	}
}

class JsonBase
{
	public var hp:Number = 10;
	protected var secret:int = 1;

	public function get level():int
	{
		return 1;
	}
}

class JsonPlayer extends JsonBase
{
	public var name:String = "p";
	public var items:Array = [1, 2];
	public var nothing:Object = null;

	override public function get level():int
	{
		return 2;
	}
}
