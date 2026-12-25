package
{
	import flash.net.navigateToURL;
	import flash.system.fscommand;
	import flash.utils.describeType;
	import flash.utils.getQualifiedClassName;
	import flash.utils.getTimer;

	// 2026-12-25: a function of Flash's written with its package is that one, also in a class with a method of the same name (Level Up!'s
	// flash.Lib, mx.utils.DescribeTypeCache in Snailiad): it was an unknown name, and before that the class's own method
	public class T_FullFunctionBesideOwn
	{
		public static function getTimer():int { return -5; }
		public static function describeType(v:*):String { return "own " + v; }
		public static function fscommand(command:String, args:String = null):void { trace("own", command); flash.system.fscommand(command, args == null ? "" : args); }
		public function getQualifiedClassName(v:*):String { return "own " + flash.utils.getQualifiedClassName(v); }
		public function navigateToURL():Function { return flash.net.navigateToURL; }

		public static function run():void
		{
			trace(getTimer(), flash.utils.getTimer() >= 0);
			var t:int = flash.utils.getTimer();
			trace(t >= 0, describeType(4), flash.utils.describeType(T_FullFunctionBesideOwn).@name);
			fscommand("fullscreen");
			var o:T_FullFunctionBesideOwn = new T_FullFunctionBesideOwn();
			trace(o.getQualifiedClassName("a"), o.navigateToURL() != null);
		}
	}
}
