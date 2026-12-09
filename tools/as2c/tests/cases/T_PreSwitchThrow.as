package
{
	// the setup lines (pre) of a case expression and of a throw's value must be emitted:
	// an E4X filter builds its list in temporaries first
	public class T_PreSwitchThrow
	{
		public static function run():void
		{
			var x:XML = <a id="1"/>;
			switch (1) {
				case 0:
					trace("zero");
					break;
				case x.(@id).length():
					trace("one");
					break;
				default:
					trace("other");
			}
			try {
				throw new Error("n" + x.(@id).length());
			} catch (e:Error) {
				trace(e.message);
			}
		}
	}
}
