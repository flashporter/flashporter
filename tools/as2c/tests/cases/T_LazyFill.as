package
{
	// 2026-12-22, Big Pixel Racing (Papervision3D BitmapMaterial.createRenderRecStorage): 101 scratch objects a material, never
	// read: 9 MB. as2c makes them as they are read (lazy_fill.py): the program sees no difference. LazyFillItem counts nothing;
	// LazyFillLoud counts how often it is made, so its list is filled at once as written.
	public class T_LazyFill
	{
		public static var made:int = 0;
		protected var scratchItems:Array;
		protected var loudItems:Array;
		protected var shownItems:Array;

		public function T_LazyFill()
		{
			this.scratchItems = new Array();
			for (var a:int = 0; a <= 100; a++) {
				this.scratchItems[a] = new LazyFillItem();
			}
			trace("counter", a);
			loudItems = [];
			var b:int = 0;
			while (b < 20) {
				loudItems[b] = new LazyFillLoud();
				b++;
			}
			shownItems = [];
			b = 0;
			while (b < 20) {
				shownItems[b] = new LazyFillItem();
				b++;
			}
			trace(made, shownItems.length);
		}

		private function depth(n:int):Number
		{
			var it:LazyFillItem = LazyFillItem(scratchItems[int(n)]);
			it.at.x += n;
			it.v.x++;
			return n > 2 ? it.at.x + it.v.x : it.at.x + it.v.x + depth(n + 1);
		}

		private function drop():void
		{
			this.scratchItems = null;
		}

		public static function run():void
		{
			var t:T_LazyFill = new T_LazyFill();
			trace(t.depth(0), t.depth(0));
			trace(t.scratchItems[100].v.y, t.scratchItems[101], t.scratchItems[-1], t.scratchItems[1.5]);
			trace(t.scratchItems[7] === t.scratchItems[7], t.scratchItems[7] === t.scratchItems[8]);
			t.drop();
			try {
				trace(t.scratchItems[0]);
			} catch (e:Error) {
				trace(e.errorID);
			}
		}
	}
}
