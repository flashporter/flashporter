// the document class of T_LoaderEmbedded: it is its own root and has the Loader's LoaderInfo while it is made
package
{
	import flash.display.MovieClip;
	import flash.display.Sprite;

	public class LoadedDocument extends MovieClip
	{
		private var first:Sprite = new Sprite(); // made before the document's own constructor

		public function LoadedDocument()
		{
			name = "document";
			var info:Boolean = root.loaderInfo == loaderInfo && loaderInfo != first.loaderInfo;
			trace("constructor: root", root == this, "info", info, "stage", stage == null, "a loose object's root", first.root);
			addChild(first);
			trace("a child's root", first.root == this, "info", first.loaderInfo == loaderInfo);
		}
	}
}
