
from urllib.parse import quote_plus
from urllib.request import Request, urlopen
import html

import feedparser
import pandas as pd
from vaderSentiment.vaderSentiment import SentimentIntensityAnalyzer


STOCK_NAMES = {
    "RELIANCE": "Reliance Industries",
    "TCS": "Tata Consultancy Services",
    "INFY": "Infosys",
    "HDFCBANK": "HDFC Bank",
    "ITC": "ITC Limited",
    "SBIN": "State Bank of India",
    "WIPRO": "Wipro",
    "LT": "Larsen and Toubro",
    "MARUTI": "Maruti Suzuki",
    "SUNPHARMA": "Sun Pharmaceutical"
}

analyzer = SentimentIntensityAnalyzer()


def fetch_news(stock, limit=25):
    company = STOCK_NAMES.get(stock.upper(), stock)

    query = f'"{company}" stock India'

    url = (
        "https://news.google.com/rss/search?q="
        + quote_plus(query)
        + "&hl=en-IN&gl=IN&ceid=IN:en"
    )

    request = Request(
        url,
        headers={"User-Agent": "Mozilla/5.0"}
    )

    try:
        with urlopen(request, timeout=15) as response:
            feed = feedparser.parse(response.read())

        articles = []

        for entry in feed.entries[:limit]:
            title = html.unescape(entry.get("title", ""))
            description = html.unescape(entry.get("summary", ""))

            scores = analyzer.polarity_scores(
                f"{title}. {description}"
            )

            compound = scores["compound"]

            if compound >= 0.05:
                sentiment = "Positive"
            elif compound <= -0.05:
                sentiment = "Negative"
            else:
                sentiment = "Neutral"

            articles.append({
                "title": title,
                "description": description,
                "source": entry.get("source", {}).get(
                    "title", "Google News"
                ),
                "published": pd.to_datetime(
                    entry.get("published", ""),
                    errors="coerce",
                    utc=True
                ),
                "link": entry.get("link", ""),
                "sentiment_score": compound,
                "sentiment": sentiment
            })

        df = pd.DataFrame(articles)

        if not df.empty:
            df = df.drop_duplicates(subset=["link"])
            df = df.sort_values(
                "published",
                ascending=False,
                na_position="last"
            ).reset_index(drop=True)

        return df, None

    except Exception as error:
        return pd.DataFrame(), str(error)


def calculate_sentiment_summary(news):
    if news.empty:
        return {
            "total": 0,
            "positive": 0,
            "negative": 0,
            "neutral": 0,
            "average_score": 0.0,
            "overall": "No data"
        }

    counts = news["sentiment"].value_counts()

    average = float(news["sentiment_score"].mean())

    if average >= 0.05:
        overall = "Positive"
    elif average <= -0.05:
        overall = "Negative"
    else:
        overall = "Neutral"

    return {
        "total": len(news),
        "positive": int(counts.get("Positive", 0)),
        "negative": int(counts.get("Negative", 0)),
        "neutral": int(counts.get("Neutral", 0)),
        "average_score": average,
        "overall": overall
    }
