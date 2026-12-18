// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "ItemList.h"
#include "ui_ItemList.h"

#include "Item.h"

using namespace ria::qdigidoc4;

ItemList::ItemList(QWidget *parent)
	: QScrollArea(parent)
	, ui(new Ui::ItemList)
{
	ui->setupUi(this);
	ui->download->hide();
	ui->count->hide();
	ui->infoIcon->hide();
	ui->emptyText->hide();
	ui->add->hide();
	connect(ui->add, &QToolButton::clicked, this, &ItemList::add);
}

ItemList::~ItemList()
{
	delete ui;
}

void ItemList::addHeader(const char *label)
{
	headerText = label;
	header = new QLabel(tr(label), this);
	header->setAlignment(Qt::AlignCenter);
	header->setStyleSheet(QStringLiteral("border-bottom: 1px solid #E7EAEF; color: #003168; font-size: 22px; padding: 16px 0px;"));
	ui->itemLayout->insertWidget(0, header);
	setTabOrder(this, header);
	setTabOrder(header, ui->header);
}

void ItemList::addTopWidget(QWidget *widget, QWidget *firstTab, QWidget *lastTab)
{
	topWidget = lastTab ? lastTab : widget;
	ui->itemLayout->insertWidget(1, widget);
	setTabOrder(ui->listHeader, firstTab ? firstTab : widget);
}

void ItemList::addHeaderWidget(Item *widget)
{
	addWidget(widget, ui->itemLayout->indexOf(ui->header), header);
	setTabOrder(widget->lastTabWidget(), ui->header);
}

void ItemList::addWidget(Item *widget, int index, QWidget *tabIndex)
{
	if(!tabIndex)
	{
		if(Item *prev = qobject_cast<Item*>(ui->itemLayout->itemAt(index - 1)->widget()))
			tabIndex = prev->lastTabWidget();
		else
			tabIndex = topWidget ? topWidget : ui->listHeader;
	}
	ui->itemLayout->insertWidget(index, widget);
	connect(widget, &Item::remove, this, &ItemList::remove);
	widget->stateChange(state);
	widget->show();
	items.push_back(widget);
	widget->initTabOrder(tabIndex);
	updateEmptyText();
}

void ItemList::addWidget(Item *widget)
{
	addWidget(widget, ui->itemLayout->indexOf(ui->add));
}

void ItemList::changeEvent(QEvent* event)
{
	if (event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		ui->listHeader->setText(tr(title));
		ui->add->setText(tr(addTitle));
		if(header)
			header->setText(tr(headerText));
		if(!ui->infoIcon->toolTip().isEmpty())
			setRecipientTooltip();
	}

	QFrame::changeEvent(event);
}

void ItemList::clear()
{
	ui->download->hide();
	ui->count->hide();

	if(header)
		header->deleteLater();
	header = nullptr;

	for(auto it = items.begin(); it != items.end(); it = items.erase(it))
		(*it)->deleteLater();
	updateEmptyText();
}

int ItemList::index(Item *item) const
{
	return items.indexOf(item);
}

void ItemList::init(ListType item, const char *header)
{
	ui->listHeader->setText(tr(title = header));
	listType = item;

	switch(item)
	{
	case AddedAdresses:
		break;
	case ToAddAdresses:
		addTitle = QT_TR_NOOP("Add all");
		break;
	case ItemAddress:
		addTitle = QT_TR_NOOP("+ Add recipient");
		ui->infoIcon->load(QStringLiteral(":/images/icon_info.svg"));
		ui->infoIcon->show();
		setRecipientTooltip();
		break;
	case ItemFile:
		addTitle = QT_TR_NOOP("+ Add more files");
		break;
	case ItemSignature:
		ui->add->hide();
		break;
	}
	ui->add->setText(tr(addTitle));
	updateEmptyText();
}

void ItemList::remove(Item *item)
{
	if(int i = index(item); i != -1)
		emit removed(i);
}

void ItemList::removeItem(int row)
{
	if(row < items.size())
		items.takeAt(row)->deleteLater();
	updateEmptyText();
}

void ItemList::setRecipientTooltip()
{
	ui->infoIcon->setToolTip(tr("RECIPIENT_MESSAGE"));
}

void ItemList::stateChange( ContainerState state )
{
	this->state = state;
	ui->add->setVisible(state & (UnsignedContainer | UnsignedSavedContainer | UnencryptedContainer));

	for(auto item: items)
		item->stateChange(state);
	updateEmptyText();
}

void ItemList::updateEmptyText()
{
	const bool empty = listType == ItemAddress && state == UnencryptedContainer && items.isEmpty();
	ui->emptyText->setVisible(empty);
	ui->header->setHidden(empty);
}
