# SPDX-License-Identifier: MIT
"""Font-tolerant comparison of Tesseract output with expected UI labels.

The shell paints its labels in Mainline Luma: a single-storey a, a low capital
W and thin strokes. Tesseract reads such frames with occasional one-glyph
substitutions ("дата" as "дота") or a lower-case capital ("windows"). These
helpers decide whether an expected label is painted without depending on those
details of the face, and without accepting a different label:

* case, accents, punctuation and runs of white space are ignored;
* the whole phrase must reach a SequenceMatcher ratio of MATCH_RATIO, so a
  phrase may lose about one glyph in seven, never a whole word;
* digits and words of up to SHORT characters must be read exactly, so
  "Last 7 days" never stands for "Last 30 days";
* a label of up to SHORT characters ("EN", "UK") is still matched as an exact,
  case-sensitive substring of the raw text, as before.
"""
from difflib import SequenceMatcher
import re
import unicodedata


MATCH_RATIO = .85
SHORT = 3
# Mixed-script OCR may emit a Latin lookalike for a Cyrillic glyph ("за" read as "sa").
# Compare a shared skeleton so that such a substitution is no error at all.
SKELETON = str.maketrans("аеорсхуікмнтвз", "aeopcxyikmhtbs")


def normalized(text):
    """Casefold, drop accents and punctuation, and collapse white space."""
    return " ".join("".join(char for char in unicodedata.normalize("NFKD", text.casefold())
                            if not unicodedata.combining(char) and (char.isalnum() or char.isspace())).split())


def ratio(candidate, target):
    """SequenceMatcher ratio of two normalized strings over the shared Latin/Cyrillic skeleton."""
    return SequenceMatcher(None, normalized(candidate).translate(SKELETON),
                           normalized(target).translate(SKELETON)).ratio()


def matches(candidate, target, threshold=MATCH_RATIO):
    """True when candidate reads as target: near-identical overall, exact in digits and short words."""
    found, wanted = normalized(candidate).translate(SKELETON), normalized(target).translate(SKELETON)
    if not wanted:
        return False
    if found == wanted:
        return True
    if re.findall(r"\d+", found) != re.findall(r"\d+", wanted):
        return False
    tokens = found.split()
    if any(len(token) <= SHORT and token not in tokens for token in wanted.split()):
        return False
    return SequenceMatcher(None, found, wanted).ratio() >= threshold


def spans(words, phrase, threshold=MATCH_RATIO):
    """Return non-overlapping (start, end) runs of words that read as phrase, left to right.

    OCR may split one painted word or join two, so runs one word shorter or
    longer than the phrase are also compared."""
    tokens = [normalized(word) for word in words]
    size = len(normalized(phrase).split())
    found, start = [], 0
    while start < len(tokens):
        if not tokens[start]:
            start += 1
            continue
        for length in dict.fromkeys((size, size - 1, size + 1)):
            end = start + length
            if length >= 1 and end <= len(tokens) and tokens[end - 1] and \
                    matches(" ".join(token for token in tokens[start:end] if token), phrase, threshold):
                found.append((start, end))
                start = end
                break
        else:
            start += 1
    return found


def count(text, phrase, threshold=MATCH_RATIO):
    """How many times phrase is painted in OCR text."""
    if len(normalized(phrase)) <= SHORT:
        return text.count(phrase)
    return len(spans(text.split(), phrase, threshold))


def contains(text, phrase, threshold=MATCH_RATIO):
    return count(text, phrase, threshold) > 0
