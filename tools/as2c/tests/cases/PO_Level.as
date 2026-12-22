package
{
	public class PO_Level extends PO_Scene
	{
		private function update(t:Number):String { return "level, " + super.update(t); }
		public function frame():String { return update(1) + "; " + this.update(2); }
		public function kept():Function { return update; }
	}
}
