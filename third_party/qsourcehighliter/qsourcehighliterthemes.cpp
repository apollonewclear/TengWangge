/*
 * Copyright (c) 2019-2020 Waqar Ahmed -- <waqar.17a@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 */

#include "qsourcehighliterthemes.h"

namespace QSourceHighlite {

static QHash<QSourceHighliter::Token, QTextCharFormat> formats()
{
    QHash<QSourceHighliter::Token, QTextCharFormat> _formats;

    QTextCharFormat defaultFormat = QTextCharFormat();

    _formats[QSourceHighliter::Token::CodeBlock] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeKeyWord] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeString] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeComment] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeType] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeOther] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeNumLiteral] = defaultFormat;
    _formats[QSourceHighliter::Token::CodeBuiltIn] = defaultFormat;

    return _formats;
}

static QHash<QSourceHighliter::Token, QTextCharFormat> monokai()
{
    QHash<QSourceHighliter::Token, QTextCharFormat> _formats = formats();

    _formats[QSourceHighliter::Token::CodeBlock].setForeground(QColor(227, 226, 214));
    _formats[QSourceHighliter::Token::CodeKeyWord].setForeground(QColor(249, 38, 114));
    _formats[QSourceHighliter::Token::CodeString].setForeground(QColor(230, 219, 116));
    _formats[QSourceHighliter::Token::CodeComment].setForeground(QColor(117, 113, 94));
    _formats[QSourceHighliter::Token::CodeType].setForeground(QColor(102, 217, 239));
    _formats[QSourceHighliter::Token::CodeOther].setForeground(QColor(249, 38, 114));
    _formats[QSourceHighliter::Token::CodeNumLiteral].setForeground(QColor(174, 129, 255));
    _formats[QSourceHighliter::Token::CodeBuiltIn].setForeground(QColor(166, 226, 46));

    return _formats;
}

static QHash<QSourceHighliter::Token, QTextCharFormat> aiCyberDark()
{
    QHash<QSourceHighliter::Token, QTextCharFormat> _formats = formats();
    QTextCharFormat kwFmt;
    kwFmt.setForeground(QColor(192, 132, 252)); // Neon Violet #C084FC
    kwFmt.setFontWeight(QFont::Bold);

    QTextCharFormat cmtFmt;
    cmtFmt.setForeground(QColor(100, 116, 139)); // Slate #64748B
    cmtFmt.setFontItalic(true);

    _formats[QSourceHighliter::Token::CodeBlock].setForeground(QColor(226, 232, 240));
    _formats[QSourceHighliter::Token::CodeKeyWord] = kwFmt;
    _formats[QSourceHighliter::Token::CodeString].setForeground(QColor(52, 211, 153));     // Emerald #34D399
    _formats[QSourceHighliter::Token::CodeComment] = cmtFmt;
    _formats[QSourceHighliter::Token::CodeType].setForeground(QColor(56, 189, 248));       // Electric Cyan #38BDF8
    _formats[QSourceHighliter::Token::CodeOther].setForeground(QColor(244, 114, 182));     // Pink #F472B6
    _formats[QSourceHighliter::Token::CodeNumLiteral].setForeground(QColor(251, 191, 36)); // Amber #FBBF24
    _formats[QSourceHighliter::Token::CodeBuiltIn].setForeground(QColor(45, 212, 191));    // Teal #2DD4BF
    return _formats;
}

static QHash<QSourceHighliter::Token, QTextCharFormat> aiDaylight()
{
    QHash<QSourceHighliter::Token, QTextCharFormat> _formats = formats();
    QTextCharFormat kwFmt;
    kwFmt.setForeground(QColor(124, 58, 237)); // Deep Violet #7C3AED
    kwFmt.setFontWeight(QFont::Bold);

    QTextCharFormat cmtFmt;
    cmtFmt.setForeground(QColor(100, 116, 139));
    cmtFmt.setFontItalic(true);

    _formats[QSourceHighliter::Token::CodeBlock].setForeground(QColor(15, 23, 42));
    _formats[QSourceHighliter::Token::CodeKeyWord] = kwFmt;
    _formats[QSourceHighliter::Token::CodeString].setForeground(QColor(5, 150, 105));      // Forest Emerald #059669
    _formats[QSourceHighliter::Token::CodeComment] = cmtFmt;
    _formats[QSourceHighliter::Token::CodeType].setForeground(QColor(2, 132, 199));        // Cobalt Cyan #0284C7
    _formats[QSourceHighliter::Token::CodeOther].setForeground(QColor(219, 39, 119));      // Rose #DB2777
    _formats[QSourceHighliter::Token::CodeNumLiteral].setForeground(QColor(217, 119, 6));  // Amber #D97706
    _formats[QSourceHighliter::Token::CodeBuiltIn].setForeground(QColor(13, 148, 136));    // Teal #0D9488
    return _formats;
}

QHash<QSourceHighliter::Token, QTextCharFormat>
        QSourceHighliterTheme::theme(QSourceHighliter::Themes theme) {
    switch (theme) {
    case QSourceHighliter::Themes::Monokai:
        return monokai();
    case QSourceHighliter::Themes::AiCyberDark:
        return aiCyberDark();
    case QSourceHighliter::Themes::AiDaylight:
        return aiDaylight();
    default:
        return aiCyberDark();
    }
}

}
