# tr
> Translate, squeeze, or delete characters from stdin.

- Uppercase text:
`echo "hello" | tr a-z A-Z`

- Delete characters (`-d`) or squeeze repeats (`-s`):
`echo "a   b" | tr -s ' '`
