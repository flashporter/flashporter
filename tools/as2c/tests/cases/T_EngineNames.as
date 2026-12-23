package
{
	import flash.display.Sprite;

	// 2026-12-23, Happy Wheels: names that only the engine's own classes have (DisplayObject.holder, sigOf, bakeOff..) belong to
	// the game when its class declares them: a class can not declare again what it can see of its parent, so Flash's
	// has no such member. HelpWindow's `private var holder:Sprite` became the engine's DisplayObject.holder and did not build.
	public class T_EngineNames
	{
		public static function run():void
		{
			var w:EngineNamesWindow = new EngineNamesWindow();
			w.graphics.drawRect(0, 0, 10, 10);
			w.graphics.beginFill(0xFF0000);
			w.graphics.drawRect(0, 0, 30, 20);
			w.graphics.endFill();
			w.addChild(new Sprite());
			trace(w.width, w.height);
			trace(w.names());
			trace(w.contentRect(), w.sigOf(4), w.contentBox());
			trace(w.hitTestPoint(5, 5), w.getBounds(w).width);
			trace(w.names());
		}
	}
}

import flash.display.Sprite;

class EngineNamesWindow extends Sprite
{
	private var holder:Sprite = new Sprite();
	public var bakeOff:String = "off";
	protected var urgent:int = 7;

	public function EngineNamesWindow()
	{
		holder.name = "mine";
	}

	public function names():String
	{
		return holder.name + " " + this.bakeOff + " " + urgent;
	}

	public function contentRect():String { return "rect"; }
	public function sigOf(n:int):String { return "sig" + n; }
	public function contentBox():int { return 3; }
}
