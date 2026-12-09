package
{
	// an else-if whose condition needs statements before it (an E4X filter): they must be
	// emitted inside the else, or the temporary they set is read unassigned
	public class T_PreElseIf
	{
		public static function run():void
		{
			var x:XML = <a id="5"/>;
			if (false) {
				trace("no");
			} else if (x.(@id).length() > 0) {
				trace("yes");
			}
			if (true) {
				trace("first");
			} else if (x.(@id).length() > 0) {
				trace("no");
			}
		}
	}
}
