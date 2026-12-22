package
{
	import flash.display.NativeWindow;
	import flash.display.Stage;

	// 2026-12-22, Samorost 1 (an AIR program): stage.nativeWindow was no member, and the first line that placed the
	// window ended the program's start with #1009. A console has one window, the stage's; what is set is read back.
	public class T_NativeWindow
	{
		public static function run():void
		{
			var s:Stage = new Stage(950, 750);
			var w:NativeWindow = s.nativeWindow;
			trace(w == s.nativeWindow, w.stage == s, w.width, w.height, w.active, w.closed);
			w.width = 1010;
			w.x = int(0.5 * (2000 - w.width));
			w.title = "a game";
			trace(w.bounds, w.title, s.stageWidth);
		}
	}
}
