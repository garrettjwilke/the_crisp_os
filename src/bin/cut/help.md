# cut
> Extract fields or character ranges from each line.

- Split on delimiter and print fields:
`echo "a:b:c" | cut -d: -f1,3`

- Extract character range:
`echo "abcdef" | cut -c2-4`
