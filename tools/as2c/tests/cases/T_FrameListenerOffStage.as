// 2026-12-24, Brackenwood's "Waterlollies": the plant that grows on its start screen listens for ENTER_FRAME and never stops. The
// timeline takes it off the stage and nothing holds it: Flash Player's collector frees it, here the list of the listening
// objects kept it, and it drew its two pictures of 720x576 to the end of the film (OUT OF MEMORY with 64 MB, Azahar).
// The film's scenes take their listener away and add it again each time they loop, off the stage as well ("y"): those were held
// as if they had never been on the stage, five scenes with two pictures of 720x480 each.
// A clip that loops off the stage makes new children, which never see the stage ("z").
// What the program still holds goes on listening, off the stage as well, and the order stays that of the first listener.
package
{
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;

	public class T_FrameListenerOffStage extends Sprite
	{
		private static var heard:int = 0;
		private static var again:int = 0;
		private static var inside:int = 0;
		private static var order:String = "";
		private static var held:T_FrameListenerOffStage;
		private var letter:String;
		public var count:int = 0;

		public function T_FrameListenerOffStage(letter:String = null)
		{
			this.letter = letter;
			if (letter != null)
				addEventListener(Event.ENTER_FRAME, onFrame);
		}

		private function onFrame(e:Event):void
		{
			count++;
			if (letter == "x")
				heard++;
			else if (letter == "z")
				inside++;
			else if (letter == "y") {
				again++;
				removeEventListener(Event.ENTER_FRAME, onFrame);
				addEventListener(Event.ENTER_FRAME, onFrame);
			} else
				order += letter;
		}

		// a few at a time, with frames between (T_ClipOffStageDead)
		private static function letGo(stage:Stage, letter:String):void
		{
			for (var i:int = 0; i < 40; i++) {
				stage.addChild(new T_FrameListenerOffStage(letter));
				if (i % 5 == 4) {
					stage.enterFrame();
					while (stage.numChildren > 1)
						stage.removeChildAt(1);
					stage.enterFrame();
				}
			}
		}

		private static function letGoInside(stage:Stage):void
		{
			for (var i:int = 0; i < 40; i++) {
				var box:Sprite = new Sprite();
				box.addChild(new T_FrameListenerOffStage("z"));
				if (i % 5 == 4) {
					box = null;
					stage.enterFrame();
				}
			}
		}

		public static function run():void
		{
			var stage:Stage = new Stage();
			held = new T_FrameListenerOffStage("a");
			var on:T_FrameListenerOffStage = new T_FrameListenerOffStage("b");
			var never:T_FrameListenerOffStage = new T_FrameListenerOffStage("c"); // (never on the stage)
			stage.addChild(on);
			stage.addChild(held);
			stage.enterFrame();
			stage.removeChild(held);
			letGo(stage, "x");
			letGo(stage, "y");
			letGoInside(stage);
			for (var cycle:int = 0; cycle < 3; cycle++) {
				NativeGc.markBegin();
				for (var i:int = 0; i < 4; i++)
					stage.enterFrame();
				NativeGc.markEnd();
				for (i = 0; i < 3; i++)
					stage.enterFrame();
			}
			heard = again = inside = 0;
			order = "";
			stage.enterFrame();
			trace("let go and still listening:", heard > 10 ? heard : "none");
			trace("those that add it again:", again > 10 ? again : "none");
			trace("in a container off the stage:", inside > 10 ? inside : "none");
			trace(order, held.count == on.count, on.count == never.count);
			stage.addChild(held); // back
			stage.enterFrame();
			trace(order);
			held.removeEventListener(Event.ENTER_FRAME, held.onFrame);
			stage.enterFrame();
			trace(order);
		}
	}
}
