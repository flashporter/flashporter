package {
	import flash.display.DisplayObject;
	import flash.display.Stage;

	/** 2026-12-18, Big Pixel Racing: its document class (PreloaderCPM) waits for ADDED_TO_STAGE in its constructor, with
	 * no `if (stage)` before it, and the engine never sent the document class that event: the game stayed black.
	 * Flash gives it ADDED_TO_STAGE once, after the constructor; its children made in the constructor got theirs when they
	 * were added (the document is on the stage then): not twice. */
	public class T_DocumentAddedToStage {
		public static function run():void {
			var st:Stage = new Stage(100, 100);
			DisplayObject.adoptingStage = st;
			DisplayObject.adoptingClass = DocProbe;
			var doc:DocProbe = new DocProbe();
			DisplayObject.adoptingStage = null;
			DisplayObject.adoptingClass = null;
			trace("made", doc.parent == st);
			st.documentReady(doc);
			trace("events", doc.addedToStage, doc.childEvents);
		}
	}
}
