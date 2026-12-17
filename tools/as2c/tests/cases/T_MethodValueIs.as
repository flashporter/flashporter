// A method used as a value on the left of `is` / `as`: `new C().m is Function` (Ruffle's avm2/function_type).
package
{
	public class T_MethodValueIs
	{
		public static function run():void
		{
			var o:MvHolder = new MvHolder();
			trace("bound " + (o.method is Function) + " " + (new MvHolder().method is Function));
			trace("static " + (MvHolder.staticMethod is Function));
			trace("object " + (o.method is Object) + " " + (o.method is MvHolder));
			var f:Function = o.method as Function;
			trace("as " + (f != null) + " " + f());
			trace("super " + new MvChild().check());
		}
	}
}

class MvHolder
{
	public function method():String
	{
		return "called";
	}

	public static function staticMethod():void
	{
	}
}

class MvChild extends MvHolder
{
	public function check():Boolean
	{
		return super.method is Function;
	}
}
