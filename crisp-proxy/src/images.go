package main

import (
	"bytes"
	"image"
	"image/color"
	_ "image/gif"
	"image/jpeg"
	_ "image/png"

	_ "golang.org/x/image/webp"
)

// transcodeImage decodes JPEG/PNG/GIF/WebP, downscales to maxWidth if larger,
// converts to grayscale (optimal for 1-bit monochrome dithering on 68k Macs),
// and re-encodes as a compact JPEG.
func transcodeImage(data []byte, contentType string, maxWidth int) ([]byte, string, error) {
	if maxWidth <= 0 {
		maxWidth = 480
	}
	img, _, err := image.Decode(bytes.NewReader(data))
	if err != nil {
		return nil, "", err
	}

	b := img.Bounds()
	srcW := b.Dx()
	srcH := b.Dy()
	if srcW <= 0 || srcH <= 0 {
		return data, contentType, nil
	}

	dstW := srcW
	dstH := srcH
	if dstW > maxWidth {
		dstH = (srcH * maxWidth) / srcW
		if dstH < 1 {
			dstH = 1
		}
		dstW = maxWidth
	}

	gray := image.NewGray(image.Rect(0, 0, dstW, dstH))
	for y := 0; y < dstH; y++ {
		sy := b.Min.Y + (y*srcH)/dstH
		for x := 0; x < dstW; x++ {
			sx := b.Min.X + (x*srcW)/dstW
			gray.SetGray(x, y, color.GrayModel.Convert(img.At(sx, sy)).(color.Gray))
		}
	}

	var out bytes.Buffer
	if err := jpeg.Encode(&out, gray, &jpeg.Options{Quality: 68}); err != nil {
		return nil, "", err
	}
	return out.Bytes(), "image/jpeg", nil
}
