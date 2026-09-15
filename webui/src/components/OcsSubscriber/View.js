import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';
import CloseIcon from 'react-icons/lib/md/close';

import PersonIcon from 'react-icons/lib/md/person';
import PhoneIcon from 'react-icons/lib/md/phone';
import StatusIcon from 'react-icons/lib/md/fiber-manual-record';
import PlanIcon from 'react-icons/lib/md/assignment';
import DateIcon from 'react-icons/lib/md/date-range';
import KeyboardControlIcon from 'react-icons/lib/md/keyboard-control';

import { Modal, Tooltip, Dimmed } from 'components';

const Wrapper = styled.div`
  display: flex;
  flex-direction: column;
  postion: relative;
  width: 1000px;

  ${media.mobile`
    width: calc(100vw - 2rem);
  `}

  background: white;
  box-shadow: 0 10px 20px rgba(0,0,0,0.19), 0 6px 6px rgba(0,0,0,0.23);
`

const Header = styled.div`
  position: relative;
  display: flex;

  background: ${oc.gray[1]};

  .title {
    padding: 1.8rem 2rem;
    color: ${oc.gray[8]};
    font-size: 1.5rem;
  }

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 8rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const Body = styled.div`
  display: block;
  margin: 1rem;

  height: 560px;
  ${media.mobile`
    height: calc(100vh - 12rem);
  `}

  overflow: scroll;
`

const Subscriber = styled.div`
  display: flex;
  flex-direction: column;
  margin: 0, auto;
  color: ${oc.gray[9]};

  .header {
    margin: 16px;
    font-size: 20px;
    font-weight: 600;
  }
  .sectionbody {
    display: flex;
  }
  .sectioncolumn {
    flex: 1;
  }
  .body {
    display: flex;
    flex-direction: row;
    flex:1;
    margin: 10px;

    .left {
      width: 100px;
      text-align: center;
      font-size: 22px;
      color: ${oc.gray[6]};
    }

    .right {
      display: flex;
      flex-direction: column;
      flex:1;

      .data {
        flex:1;
        font-size: 16px;
        margin: 6px;
      }
    }
  }
`

const View = ({ visible, disableOnClickOutside, subscriber, onEdit, onDelete, onHide }) => {
  const imsi = (subscriber || {}).imsi;
  const msisdn = (subscriber || {}).msisdn;
  const status = (subscriber || {}).status || 'active';
  const plan_id = (subscriber || {}).plan_id;
  const created_at = (subscriber || {}).created_at;
  const updated_at = (subscriber || {}).updated_at;

  const formatDate = (dateStr) => {
    if (!dateStr) return '-';
    try {
      return new Date(dateStr).toLocaleString();
    } catch (e) {
      return dateStr;
    }
  };

  return (
    <div>
      <Modal
        visible={visible}
        onOutside={onHide}
        disableOnClickOutside={disableOnClickOutside}>
        <Wrapper>
          <Header>
            <div className="title">{imsi}</div>
            <div className="actions">
              <Tooltip content='Edit' width="60px">
                <CircleButton onClick={() => onEdit(imsi)}><EditIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Delete' width="60px">
                <CircleButton className="delete" onClick={() => onDelete(imsi)}><DeleteIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Close' width="60px">
                <CircleButton className="delete" onClick={onHide}><CloseIcon/></CircleButton>
              </Tooltip>
            </div>
          </Header>
          <Body>
            <Subscriber>
              <div className="header">
                Tariff Subscriber Information
              </div>
              <div className="sectionbody">
                <div className="sectioncolumn">
                  <div className="body">
                    <div className="left">
                      <PhoneIcon/>
                    </div>
                    <div className="right">
                      <div className="data">
                        {msisdn || '-'}
                        <span style={{color:oc.gray[5]}}><KeyboardControlIcon/>MSISDN</span>
                      </div>
                    </div>
                  </div>
                  <div className="body">
                    <div className="left">
                      <StatusIcon/>
                    </div>
                    <div className="right">
                      <div className="data">
                        {status}
                        <span style={{color:oc.gray[5]}}><KeyboardControlIcon/>Status</span>
                      </div>
                    </div>
                  </div>
                  <div className="body">
                    <div className="left">
                      <PlanIcon/>
                    </div>
                    <div className="right">
                      <div className="data">
                        {plan_id || '-'}
                        <span style={{color:oc.gray[5]}}><KeyboardControlIcon/>Plan ID</span>
                      </div>
                    </div>
                  </div>
                </div>
                <div className="sectioncolumn">
                  <div className="body">
                    <div className="left">
                      <DateIcon/>
                    </div>
                    <div className="right">
                      <div className="data">
                        {formatDate(created_at)}
                        <span style={{color:oc.gray[5]}}><KeyboardControlIcon/>Created At</span>
                      </div>
                    </div>
                  </div>
                  <div className="body">
                    <div className="left">
                      <DateIcon/>
                    </div>
                    <div className="right">
                      <div className="data">
                        {formatDate(updated_at)}
                        <span style={{color:oc.gray[5]}}><KeyboardControlIcon/>Updated At</span>
                      </div>
                    </div>
                  </div>
                </div>
              </div>
            </Subscriber>
          </Body>
        </Wrapper>
      </Modal>
      <Dimmed visible={visible}/>
    </div>
  )
}

export default View;
