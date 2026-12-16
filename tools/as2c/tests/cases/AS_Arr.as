package
{
	public dynamic class AS_Arr extends Array
	{
		public function AS_Arr(a:*, b:* = undefined, c:* = undefined)
		{
			if (b === undefined)
				super(a);
			else
				super(a, b, c);
		}
	}
}
