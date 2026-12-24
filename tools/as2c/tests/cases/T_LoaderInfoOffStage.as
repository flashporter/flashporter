package {
	import flash.display.Sprite;
	import flash.display.Stage;

	/** 2026-12-24: an object that is not on the stage had a loaderInfo. In Flash it is null: OpenFL's test_loaderInfo
	 * (tests/displayobject/src/DisplayObjectTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. */
	public class T_LoaderInfoOffStage {
		public static function run():void {
			var stage:Stage = new Stage(), box:Sprite = new Sprite(), s:Sprite = new Sprite();
			trace(s.loaderInfo);
			box.addChild(s);
			trace(s.loaderInfo);
			stage.addChild(box);
			trace(s.loaderInfo != null, s.loaderInfo == stage.loaderInfo);
			box.removeChild(s);
			trace(s.loaderInfo);
		}
	}
}
