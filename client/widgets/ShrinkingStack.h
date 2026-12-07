// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once
#include <QtGui/QResizeEvent>
#include <QtWidgets/QLayout>
#include <QtWidgets/QStackedWidget>

class ShrinkingStack final : public QStackedWidget
{
public:
	explicit ShrinkingStack(QWidget *parent = nullptr)
		: QStackedWidget(parent)
	{
		// QStackedLayout would set the minimum size to that of the largest page;
		// the pages not shown must not hold the size
		layout()->setSizeConstraint(QLayout::SetNoConstraint);
		connect(this, &QStackedWidget::currentChanged, this, &QWidget::updateGeometry);
	}
	QSize sizeHint() const final {
		return currentWidget() ? pageSize(currentWidget()->sizeHint()) : QStackedWidget::sizeHint();
	}
	QSize minimumSizeHint() const final {
		return currentWidget() ? pageSize(currentWidget()->minimumSizeHint()) : QStackedWidget::minimumSizeHint();
	}
	// A page with wrapped labels would make the parent layout ask for height-for-width,
	// which QWidgetItem takes from QStackedLayout: the tallest of all pages, hidden ones
	// included. Without it the layout falls back to sizeHint(), the current page's.
	bool hasHeightForWidth() const final {
		return false;
	}

protected:
	void resizeEvent(QResizeEvent *event) final {
		QStackedWidget::resizeEvent(event);
		if(event->size().width() != event->oldSize().width())
			updateGeometry();
	}

private:
	// sizeHint() of a wrapped label guesses its shape; take the height at the width the page gets
	QSize pageSize(QSize size) const {
		if(QWidget *page = currentWidget(); page->hasHeightForWidth() && testAttribute(Qt::WA_Resized))
			size.setHeight(page->heightForWidth(width()));
		return size;
	}
};
